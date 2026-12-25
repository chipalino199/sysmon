// SysMon 2.0 — программный комплекс для мониторинга, диагностики и администрирования Windows.
//
// Модули:
//   1. Мониторинг        — CPU, ОЗУ, виртуальная память, диск, аптайм, график истории
//   2. Диагностика       — правила с порогами, оценка 0–100, рекомендации
//   3. Администрирование — список процессов, завершение процесса, очистка временных файлов
//   4. Отчёты            — HTML-отчёт с графиком истории
// Интерфейс: WinAPI + GDI+ (собственная отрисовка, анимации, светлая и тёмная темы).
// Сборка: build.bat (MinGW-w64 x86_64 или Visual Studio).

#include "ui_kit.h"
#include <windowsx.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <shellapi.h>
#include <shlobj.h>

#ifdef _MSC_VER
#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "msimg32.lib")
#endif

using namespace ui;

static const wchar_t* APP_VER = L"2.0";

static const int HISTORY_MAX = 90;
enum { T_METRICS = 1, T_ANIM = 2, T_REFRESH = 3, T_TOAST = 4 };
enum { WM_PROCS = WM_APP + 1, WM_CLEANDONE = WM_APP + 2 };
enum { B_THEME, B_ABOUT, B_REPORT, B_CLEAN, B_KILL, B_REFRESH, B_ZOOM, B_OVL, B_MOK, B_MCANCEL, B_COUNT };
enum { MK_NONE, MK_KILL, MK_CLEAN, MK_ABOUT };

// =====================================================================
//  ДАННЫЕ
// =====================================================================
struct Metrics {
    double cpu = 0, ram = 0, swap = 0, disk = 0, uptimeH = 0, totalGB = 0, freeDiskGB = 0, diskTotalGB = 0;
    std::wstring diskName = L"C:\\";
};
static Metrics M;
static std::vector<double> histCpu, histRam, histSwap, histDisk;

// Сведения о компьютере (читаются один раз при запуске) — заполняют свободное место в окне
struct SysInfo {
    std::wstring host, os, cpu;
};
static SysInfo SI;
static ULONGLONG pIdle = 0, pKernel = 0, pUser = 0;
static DWORD numCores = 1;

// Пороги {внимание, критично}: 0 — процессор, 1 — ОЗУ, 2 — виртуальная память, 3 — диск
static double TH[4][2] = {{70, 90}, {75, 90}, {40, 70}, {80, 92}};

struct Advice {
    int level;  // 0 — совет, 1 — внимание, 2 — критично
    std::wstring title, text;
};
static std::vector<Advice> advices;
static int score = 100;
static int gLevel[4] = {0, 0, 0, 0};

struct ProcInfo {
    DWORD pid, threads;
    ULONGLONG mem;
    std::wstring name;
    double cpu = 0;  // загрузка процессора процессом, %
};
static std::vector<ProcInfo> procs;
static DWORD selPid = 0;
static ULONGLONG maxMem = 1;

static ULONGLONG ft64(const FILETIME& f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; }

static std::string toUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

static std::wstring htmlEscape(const std::wstring& s) {
    std::wstring r;
    for (size_t i = 0; i < s.size(); ++i) {
        wchar_t c = s[i];
        if (c == L'&') r += L"&amp;";
        else if (c == L'<') r += L"&lt;";
        else if (c == L'>') r += L"&gt;";
        else r += c;
    }
    return r;
}

// ---------- 1. МОНИТОРИНГ ----------
static float chartShift = 0;

static void pushHist(std::vector<double>& h, double v) {
    h.push_back(v);
    if ((int)h.size() > HISTORY_MAX) h.erase(h.begin());
}

static int diskTick = 0;

static void sampleMetrics() {
    FILETIME fi, fk, fu;
    if (GetSystemTimes(&fi, &fk, &fu)) {
        ULONGLONG I = ft64(fi), K = ft64(fk), U = ft64(fu);
        if (pKernel || pUser) {
            ULONGLONG total = (K - pKernel) + (U - pUser), idle = I - pIdle;
            if (total > 0) M.cpu = 100.0 * (double)(total - idle) / (double)total;
        }
        pIdle = I; pKernel = K; pUser = U;  // время ядра уже включает время простоя
    }
    MEMORYSTATUSEX ms;
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        M.ram = (double)ms.dwMemoryLoad;
        M.totalGB = (double)ms.ullTotalPhys / 1073741824.0;
        if (ms.ullTotalPageFile > 0) M.swap = 100.0 * (1.0 - (double)ms.ullAvailPageFile / (double)ms.ullTotalPageFile);
    }
    if (diskTick++ % 5 == 0) {  // диск опрашиваем раз в 5 секунд: на старых HDD это самый «дорогой» вызов
        wchar_t win[MAX_PATH] = L"C:\\";
        GetWindowsDirectoryW(win, MAX_PATH);
        std::wstring root(win, win + 3);  // например «C:\»
        M.diskName = root;
        ULARGE_INTEGER avail, total, freeB;
        if (GetDiskFreeSpaceExW(root.c_str(), &avail, &total, &freeB) && total.QuadPart > 0) {
            M.disk = 100.0 * (1.0 - (double)freeB.QuadPart / (double)total.QuadPart);
            M.freeDiskGB = (double)freeB.QuadPart / 1073741824.0;
            M.diskTotalGB = (double)total.QuadPart / 1073741824.0;
        }
    }
    M.uptimeH = (double)GetTickCount64() / 3600000.0;
    pushHist(histCpu, M.cpu);
    pushHist(histRam, M.ram);
    pushHist(histSwap, M.swap);
    pushHist(histDisk, M.disk);
    chartShift = liteMode() ? 0.0f : 1.0f;  // плавный «сдвиг» графика — только на нормальных компьютерах
}

// ---------- сведения о системе ----------
static std::wstring regText(const wchar_t* sub, const wchar_t* name) {
    wchar_t buf[256];
    DWORD sz = sizeof(buf) - sizeof(wchar_t);
    ZeroMemory(buf, sizeof(buf));
    if (RegGetValueW(HKEY_LOCAL_MACHINE, sub, name, RRF_RT_REG_SZ, nullptr, buf, &sz) == ERROR_SUCCESS) return buf;
    return L"";
}

static std::wstring trimW(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t')) ++a;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t')) --b;
    std::wstring r = s.substr(a, b - a);
    size_t p;
    while ((p = r.find(L"  ")) != std::wstring::npos) r.erase(p, 1);
    return r;
}

static void loadSysInfo() {
    wchar_t host[MAX_COMPUTERNAME_LENGTH + 2] = L"";
    DWORD n = MAX_COMPUTERNAME_LENGTH + 1;
    if (GetComputerNameW(host, &n)) SI.host = host;
    SI.cpu = trimW(regText(L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString"));
    const wchar_t* cv = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    std::wstring prod = regText(cv, L"ProductName"), ver = regText(cv, L"DisplayVersion");
    if (ver.empty()) ver = regText(cv, L"ReleaseId");
    int build = _wtoi(regText(cv, L"CurrentBuildNumber").c_str());
    if (build >= 22000) {  // в реестре Windows 11 по-прежнему называется «Windows 10»
        size_t q = prod.find(L"Windows 10");
        if (q != std::wstring::npos) prod.replace(q, 10, L"Windows 11");
    }
    SI.os = prod;
    if (!ver.empty()) SI.os += L" " + ver;
}

// =====================================================================
//  ДОПОЛНИТЕЛЬНЫЕ ДАННЫЕ: ядра, сеть, питание, автозагрузка
//  Всё это считается только когда соответствующая вкладка открыта и окно видно.
// =====================================================================
static double coreLoad[64];
static int coreCount = 0;
static double netDown = 0, netUp = 0;  // байт/с
static int batPercent = -1;
static bool hasBattery = false, onAC = true;
static std::vector<ProcInfo> topCpu;

struct AutoItem {
    std::wstring name, cmd;
    bool hklm, enabled;
};
static std::vector<AutoItem> autoItems;
static ULONGLONG autoLoadedAt = 0;
static int advTab = 0;  // 0 — советы, 1 — нагрузка, 2 — автозагрузка
static Anim aTabInd, aTabFade, aAuto[24];
static R rTab[3], rAutoSw[24];
static int hoverTab = -1, hoverAuto = -1;

// --- загрузка по ядрам (NtQuerySystemInformation, класс SystemProcessorPerformanceInformation) ---
struct CoreRaw {
    LONGLONG idle, kernel, user, dpc, intr;
    ULONG cnt, pad;
};
static CoreRaw prevCore[64];
static bool haveCore = false;

static void sampleCores() {
    typedef LONG(WINAPI * Fn)(ULONG, PVOID, ULONG, PULONG);
    static Fn f = reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation"));
    if (!f) return;
    CoreRaw cur[64];
    ULONG n = numCores > 64 ? 64 : numCores, len = 0;
    if (f(8, cur, n * (ULONG)sizeof(CoreRaw), &len) != 0) return;
    ULONG got = len / (ULONG)sizeof(CoreRaw);
    if (got < n) n = got;
    for (ULONG i = 0; i < n; ++i) {
        if (haveCore) {
            LONGLONG di = cur[i].idle - prevCore[i].idle, dt = (cur[i].kernel - prevCore[i].kernel) + (cur[i].user - prevCore[i].user);
            coreLoad[i] = dt > 0 ? 100.0 * (double)(dt - di) / (double)dt : 0.0;
            if (coreLoad[i] < 0) coreLoad[i] = 0;
            if (coreLoad[i] > 100) coreLoad[i] = 100;
        }
        prevCore[i] = cur[i];
    }
    haveCore = true;
    coreCount = (int)n;
}

// --- сеть (GetIfTable из iphlpapi, подгружается динамически) ---
struct IfRow {
    WCHAR name[256];
    DWORD index, type, mtu, speed, physLen;
    BYTE phys[8];
    DWORD admin, oper, lastChange, inOct, inU, inNU, inDisc, inErr, inUnk, outOct, outU, outNU, outDisc, outErr, outQLen, descrLen;
    BYTE descr[256];
};
static_assert(sizeof(IfRow) == 860, "IfRow size");

static void sampleNet() {
    typedef DWORD(WINAPI * Fn)(void*, PULONG, BOOL);
    static HMODULE m = LoadLibraryW(L"iphlpapi.dll");
    static Fn f = m ? reinterpret_cast<Fn>(GetProcAddress(m, "GetIfTable")) : nullptr;
    static std::vector<BYTE> buf(24000);
    static DWORD pIn = 0, pOut = 0;
    static ULONGLONG pT = 0;
    static bool have = false;
    if (!f) return;
    ULONG sz = (ULONG)buf.size();
    DWORD r = f(buf.data(), &sz, FALSE);
    if (r == ERROR_INSUFFICIENT_BUFFER) {
        buf.resize(sz);
        r = f(buf.data(), &sz, FALSE);
    }
    if (r != NO_ERROR) return;
    DWORD cnt = *(DWORD*)buf.data(), inSum = 0, outSum = 0;
    const IfRow* rows = (const IfRow*)(buf.data() + sizeof(DWORD));
    for (DWORD i = 0; i < cnt && (i + 1) * sizeof(IfRow) + sizeof(DWORD) <= buf.size(); ++i) {
        if (rows[i].type == 24 || rows[i].oper != 5) continue;  // без петли (loopback) и неработающих адаптеров
        inSum += rows[i].inOct;
        outSum += rows[i].outOct;
    }
    ULONGLONG now = GetTickCount64();
    if (have && now > pT && now - pT < 8000) {
        double dt = (double)(now - pT) / 1000.0;
        netDown = (double)(DWORD)(inSum - pIn) / dt;
        netUp = (double)(DWORD)(outSum - pOut) / dt;
    }
    pIn = inSum;
    pOut = outSum;
    pT = now;
    have = true;
}

static void samplePower() {
    SYSTEM_POWER_STATUS sp;
    if (!GetSystemPowerStatus(&sp)) return;
    hasBattery = sp.BatteryFlag != 128 && sp.BatteryFlag != 255;
    onAC = sp.ACLineStatus == 1;
    batPercent = sp.BatteryLifePercent <= 100 ? (int)sp.BatteryLifePercent : -1;
}

// --- автозагрузка (разделы Run; отключение — через StartupApproved, как в Диспетчере задач) ---
static const wchar_t* RUN_KEY = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* APPROVED_KEY = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";

static void loadAutostart() {
    autoItems.clear();
    for (int k = 0; k < 2 && autoItems.size() < 24; ++k) {
        HKEY root = k ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER, h = nullptr;
        if (RegOpenKeyExW(root, RUN_KEY, 0, KEY_READ, &h) != ERROR_SUCCESS) continue;
        for (DWORD i = 0; autoItems.size() < 24; ++i) {
            wchar_t name[256], data[1024];
            DWORD nl = 256, dl = sizeof(data) - sizeof(wchar_t), type = 0;
            ZeroMemory(data, sizeof(data));
            if (RegEnumValueW(h, i, name, &nl, nullptr, &type, (LPBYTE)data, &dl) != ERROR_SUCCESS) break;
            if (type != REG_SZ && type != REG_EXPAND_SZ) continue;
            AutoItem it;
            it.name = name;
            it.cmd = data;
            it.hklm = k == 1;
            it.enabled = true;
            BYTE b[12];
            DWORD bl = sizeof(b);
            if (RegGetValueW(root, APPROVED_KEY, name, RRF_RT_REG_BINARY, nullptr, b, &bl) == ERROR_SUCCESS && bl >= 1) it.enabled = (b[0] & 1) == 0;
            autoItems.push_back(it);
        }
        RegCloseKey(h);
    }
    for (size_t i = 0; i < autoItems.size(); ++i) aAuto[i].snap(autoItems[i].enabled ? 1.0f : 0.0f);
    autoLoadedAt = GetTickCount64();
}

static bool setAutoEnabled(const AutoItem& it, bool on) {
    HKEY h = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, APPROVED_KEY, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &h, nullptr) != ERROR_SUCCESS) return false;
    BYTE b[12];
    ZeroMemory(b, sizeof(b));
    b[0] = on ? 2 : 3;
    if (!on) {
        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        memcpy(b + 4, &ft, 8);
    }
    LONG r = RegSetValueExW(h, it.name.c_str(), 0, REG_BINARY, b, sizeof(b));
    RegCloseKey(h);
    return r == ERROR_SUCCESS;
}

// ---------- 2. ДИАГНОСТИКА ----------
static int levelOf(double v, const double th[2]) { return v >= th[1] ? 2 : (v >= th[0] ? 1 : 0); }

static void addAdvice(int level, const std::wstring& title, const std::wstring& text) {
    Advice a;
    a.level = level;
    a.title = title;
    a.text = text;
    advices.push_back(a);
}

static void diagnose() {
    advices.clear();
    score = 100;
    const double val[4] = {M.cpu, M.ram, M.swap, M.disk};
    std::wstring names[4] = {L"Нагрузка процессора", L"Оперативная память", L"Виртуальная память", L"Диск " + M.diskName};
    const wchar_t* warnTxt[4] = {L"Посмотрите «тяжёлые» процессы в списке.", L"Закройте лишние программы и вкладки браузера.",
                                 L"Система начала активно использовать диск вместо ОЗУ.",
                                 L"Нажмите «Очистить temp», чтобы освободить место."};
    const wchar_t* critTxt[4] = {L"Завершите зависшие процессы, проверьте ПК антивирусом.",
                                 L"Памяти не хватает: закройте приложения или добавьте ОЗУ.",
                                 L"Сильное замедление из-за нехватки памяти.", L"Диск почти заполнен — удалите ненужные файлы."};
    for (int i = 0; i < 4; ++i) {
        int lvl = levelOf(val[i], TH[i]);
        gLevel[i] = lvl;
        if (lvl == 2) {
            score -= 25;
            addAdvice(2, names[i] + fmt(L": %.0f%%", val[i]), critTxt[i]);
        } else if (lvl == 1) {
            score -= 10;
            addAdvice(1, names[i] + fmt(L": %.0f%%", val[i]), warnTxt[i]);
        }
    }
    if (M.uptimeH > 24.0 * 14) {
        score -= 5;
        addAdvice(0, L"Давно не было перезагрузки",
                  fmt(L"Компьютер работает %.0f ч без перезагрузки. Перезагрузите его, чтобы применились обновления.", M.uptimeH));
    }
    if (score < 0) score = 0;
}

static std::wstring uptimeText() {
    ULONGLONG sec = GetTickCount64() / 1000ULL;
    unsigned long d = (unsigned long)(sec / 86400ULL), h = (unsigned long)((sec % 86400ULL) / 3600ULL),
                  m = (unsigned long)((sec % 3600ULL) / 60ULL);
    if (d > 0) return fmt(L"%lu д %lu ч", d, h);
    if (h > 0) return fmt(L"%lu ч %lu мин", h, m);
    return fmt(L"%lu мин", m);
}

// ---------- 3. АДМИНИСТРИРОВАНИЕ ----------
static std::map<DWORD, ULONGLONG> prevCpuT;
static ULONGLONG prevCpuWall = 0;

static void collectProcs(std::vector<ProcInfo>& v) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    FILETIME wf;
    GetSystemTimeAsFileTime(&wf);
    ULONGLONG wall = ft64(wf), dWall = prevCpuWall ? wall - prevCpuWall : 0;
    std::map<DWORD, ULONGLONG> curT;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            ProcInfo p;
            p.pid = pe.th32ProcessID;
            p.threads = pe.cntThreads;
            p.name = pe.szExeFile;
            p.mem = 0;
            HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.pid);
            if (h) {
                PROCESS_MEMORY_COUNTERS pmc;
                if (GetProcessMemoryInfo(h, &pmc, sizeof(pmc))) p.mem = pmc.WorkingSetSize;
                FILETIME c, e, k, u;
                if (GetProcessTimes(h, &c, &e, &k, &u)) {
                    ULONGLONG t = ft64(k) + ft64(u);
                    curT[p.pid] = t;
                    std::map<DWORD, ULONGLONG>::iterator it = prevCpuT.find(p.pid);
                    if (it != prevCpuT.end() && dWall > 0 && t >= it->second) {
                        p.cpu = 100.0 * (double)(t - it->second) / (double)dWall / (double)(numCores ? numCores : 1);
                        if (p.cpu > 100.0) p.cpu = 100.0;
                    }
                }
                CloseHandle(h);
            }
            v.push_back(p);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    prevCpuT.swap(curT);
    prevCpuWall = wall;
    std::sort(v.begin(), v.end(), [](const ProcInfo& a, const ProcInfo& b) { return a.mem > b.mem; });
}

static void applyProcs(std::vector<ProcInfo>& v) {
    procs.swap(v);
    maxMem = 1;
    for (size_t i = 0; i < procs.size(); ++i)
        if (procs[i].mem > maxMem) maxMem = procs[i].mem;
    topCpu.clear();  // пять самых «прожорливых» по процессору
    std::vector<ProcInfo> tmp(procs);
    size_t n = tmp.size() < 5 ? tmp.size() : 5;
    std::partial_sort(tmp.begin(), tmp.begin() + n, tmp.end(), [](const ProcInfo& a, const ProcInfo& b) { return a.cpu > b.cpu; });
    for (size_t i = 0; i < n; ++i)
        if (tmp[i].cpu >= 0.05 && tmp[i].pid != 0) topCpu.push_back(tmp[i]);
}

static int procIndex(DWORD pid) {
    for (size_t i = 0; i < procs.size(); ++i)
        if (procs[i].pid == pid) return (int)i;
    return -1;
}

static void scanDir(const std::wstring& dir, ULONGLONG cutoff, bool del, ULONGLONG& bytes, int& cnt) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;  // в ссылки не заходим
        std::wstring p = dir + n;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            scanDir(p + L"\\", cutoff, del, bytes, cnt);
        } else if (ft64(fd.ftLastWriteTime) < cutoff) {
            ULONGLONG sz = ((ULONGLONG)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            if (!del || DeleteFileW(p.c_str())) {
                bytes += sz;
                cnt++;
            }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static bool tempInfo(std::wstring& path, ULONGLONG& cutoff) {
    wchar_t tmp[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, tmp);
    if (n == 0 || n > MAX_PATH) return false;
    path = tmp;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    cutoff = ft64(now) - 7ULL * 24ULL * 3600ULL * 10000000ULL;  // старше 7 дней
    return true;
}

// =====================================================================
//  СОСТОЯНИЕ ИНТЕРФЕЙСА
// =====================================================================
static HWND hMain = nullptr;
static Back back;
static float S = 1.0f;  // масштаб (DPI)
static bool darkMode = true;
static Anim themeA;  // 0 — светлая, 1 — тёмная
static Anim aGauge[4], aLevel[4], aScore, aScoreLvl, aScroll, aHov[B_COUNT], aPress[B_COUNT], aToast;
static float appearT = 0;
static bool animRunning = false;
static ULONGLONG lastTick = 0;
static int hoverBtn = -1, hoverRow = -1, pressBtn = -1;
static bool mouseTracked = false;
static std::wstring toastText;

struct ModalState {
    int kind = MK_NONE;
    bool open = false;
    bool danger = false;
    Anim a;
    std::wstring title, body, okText, cancelText, name;
    DWORD pid = 0;
};
static ModalState modal;

static R rHead, rGauge[4], rScore, rChart, rProcs, rAdv, rFoot, rPhead, rPlist;
static R rBtn[B_COUNT];
static float rowH = 32.0f;

static void startAnim();

static void toast(const std::wstring& s) {
    toastText = s;
    aToast.speed = 12.0f;
    aToast.set(1.0f);
    SetTimer(hMain, T_TOAST, 3200, nullptr);  // скрыть уведомление (отдельный таймер — без постоянной перерисовки)
    startAnim();
}

static std::wstring settingsPath(bool create) {
    wchar_t ap[MAX_PATH] = L"";
    if (!GetEnvironmentVariableW(L"APPDATA", ap, MAX_PATH)) return L"";
    std::wstring d = std::wstring(ap) + L"\\SysMon";
    if (create) CreateDirectoryW(d.c_str(), nullptr);
    return d + L"\\settings.ini";
}

static int iniLite = -1;
static bool trayEnabled = true, alertsOn = true;

// Размер интерфейса: 0 — «Авто» (по размеру окна), иначе проценты от системного масштаба
static const int ZOOMS[] = {0, 80, 90, 100, 115, 130, 150, 175};
static int uiZoom = 0;
static float dpiS = 1.0f;

static void applyScale(int W, int H) {
    if (W <= 0 || H <= 0) return;
    float fit = std::min((float)W / (1160.0f * dpiS), (float)H / (660.0f * dpiS));  // сколько реально помещается
    float z = uiZoom ? uiZoom / 100.0f : std::min(1.9f, fit * 0.96f);
    z = std::max(0.75f, std::min(z, std::max(fit, 0.75f)));
    S = dpiS * std::floor(z * 20.0f + 0.5f) / 20.0f;
    FONT_SCALE = S;
}

#include "overlay.h"

static void loadSettings() {
    darkMode = systemDark();
    std::wstring p = settingsPath(false);
    if (p.empty()) return;
    int v = (int)GetPrivateProfileIntW(L"ui", L"dark", -1, p.c_str());
    if (v == 0) darkMode = false;
    else if (v == 1) darkMode = true;
    iniLite = (int)GetPrivateProfileIntW(L"ui", L"lite", -1, p.c_str());  // -1 авто, 0 выключен, 1 включён
    uiZoom = (int)GetPrivateProfileIntW(L"ui", L"zoom", 0, p.c_str());
    if (uiZoom != 0 && (uiZoom < 80 || uiZoom > 175)) uiZoom = 0;
    trayEnabled = GetPrivateProfileIntW(L"ui", L"tray", 1, p.c_str()) != 0;      // сворачивать в трей
    alertsOn = GetPrivateProfileIntW(L"ui", L"alerts", 1, p.c_str()) != 0;       // уведомления о высокой нагрузке
    const wchar_t* keys[4] = {L"cpu", L"ram", L"swap", L"disk"};  // свои пороги: [thresholds] cpu=70,90
    for (int i = 0; i < 4; ++i) {
        wchar_t b[64] = L"";
        GetPrivateProfileStringW(L"thresholds", keys[i], L"", b, 64, p.c_str());
        double w = 0, c = 0;
        if (swscanf(b, L"%lf,%lf", &w, &c) == 2 && w > 0 && c > w && c <= 100) {
            TH[i][0] = w;
            TH[i][1] = c;
        }
    }
}

static void saveSettings() {
    std::wstring p = settingsPath(true);
    if (p.empty()) return;
    WritePrivateProfileStringW(L"ui", L"dark", darkMode ? L"1" : L"0", p.c_str());
}

static void applyDwm() {
    const Theme& t = darkMode ? DARK : LIGHT;
    dwmTheme(hMain, darkMode, t.bg, t.text);
}

// ---------- значок в трее ----------
enum { WM_TRAYICON = WM_APP + 10 };
static bool trayOn = false;

static void trayNotify(DWORD msg, const wchar_t* tip, const wchar_t* balloonTitle = nullptr, const wchar_t* balloonText = nullptr) {
    NOTIFYICONDATAW nid;
    ZeroMemory(&nid, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = hMain;
    nid.uID = 1;
    nid.uFlags = NIF_MESSAGE | NIF_TIP | NIF_ICON;
    nid.uCallbackMessage = WM_TRAYICON;
    nid.hIcon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    lstrcpynW(nid.szTip, tip, 120);
    if (balloonTitle) {
        nid.uFlags |= NIF_INFO;
        lstrcpynW(nid.szInfoTitle, balloonTitle, 60);
        lstrcpynW(nid.szInfo, balloonText ? balloonText : L"", 200);
        nid.dwInfoFlags = NIIF_WARNING;
    }
    Shell_NotifyIconW(msg, &nid);
    if (nid.hIcon) DestroyIcon(nid.hIcon);
}
static void trayAdd() {
    if (trayOn) return;
    trayNotify(NIM_ADD, L"SysMon");
    trayOn = true;
}
static void trayRemove() {
    if (!trayOn) return;
    NOTIFYICONDATAW nid;
    ZeroMemory(&nid, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = hMain;
    nid.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    trayOn = false;
}
static void trayTip() {
    if (!trayOn) return;
    trayNotify(NIM_MODIFY, fmt(L"SysMon · ЦП %d%% · ОЗУ %d%%", (int)(M.cpu + 0.5), (int)(M.ram + 0.5)).c_str());
}
static void trayRestore() {
    ShowWindow(hMain, SW_SHOW);
    ShowWindow(hMain, SW_RESTORE);
    SetForegroundWindow(hMain);
}
static void trayMenu() {
    POINT pt;
    GetCursorPos(&pt);
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, 1001, L"Открыть SysMon");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 1002, L"Выход");
    SetForegroundWindow(hMain);
    int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hMain, nullptr);
    DestroyMenu(m);
    PostMessageW(hMain, WM_NULL, 0, 0);
    if (c == 1001) trayRestore();
    else if (c == 1002) {
        trayRemove();
        DestroyWindow(hMain);
    }
}

// ---------- уведомление о длительной высокой нагрузке ----------
static void checkAlerts() {
    static int hi = 0;
    static ULONGLONG last = 0;
    if (!alertsOn) return;
    hi = (M.cpu >= 90.0 || M.ram >= 92.0) ? hi + 1 : 0;
    if (hi < 60) return;
    ULONGLONG now = GetTickCount64();
    if (last && now - last < 600000ULL) return;  // не чаще раза в 10 минут
    last = now;
    hi = 0;
    std::wstring msg = M.cpu >= 90.0 ? fmt(L"Процессор загружен на %.0f%% уже больше минуты.", M.cpu) : fmt(L"Память заполнена на %.0f%% уже больше минуты.", M.ram);
    if (trayOn) trayNotify(NIM_MODIFY, L"SysMon", L"SysMon: высокая нагрузка", msg.c_str());
    else toast(msg);
}

// ---------- журнал оценки: раз в минуту одна строка в history.csv ----------
static void logHistory() {
    static int n = 0;
    if (++n % 60) return;
    diagnose();
    std::wstring p = settingsPath(true);
    if (p.empty()) return;
    p = p.substr(0, p.size() - 12) + L"history.csv";  // длина «settings.ini» = 12
    WIN32_FILE_ATTRIBUTE_DATA fa;
    bool isNew = true;
    if (GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fa)) {
        isNew = false;
        if (fa.nFileSizeLow > 512 * 1024) {  // файл не растёт бесконечно
            DeleteFileW(p.c_str());
            isNew = true;
        }
    }
    FILE* f = _wfopen(p.c_str(), L"ab");
    if (!f) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    std::wstring line;
    if (isNew) line = L"\uFEFFДата и время;Оценка;ЦП %;ОЗУ %;Диск %\r\n";
    line += fmt(L"%04d-%02d-%02d %02d:%02d;%d;%.0f;%.0f;%.0f\r\n", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, score, M.cpu, M.ram, M.disk);
    std::string u = toUtf8(line);
    fwrite(u.data(), 1, u.size(), f);
    fclose(f);
}

// =====================================================================
//  ДЕЙСТВИЯ
// =====================================================================
// ---------- фоновые потоки (интерфейс не «зависает») ----------
static volatile LONG procBusy = 0, cleanBusy = 0;

static DWORD WINAPI procThread(LPVOID) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);  // не мешаем интерфейсу и другим программам
    std::vector<ProcInfo>* v = new std::vector<ProcInfo>();
    collectProcs(*v);
    PostMessageW(hMain, WM_PROCS, 0, (LPARAM)v);
    return 0;
}

static void refreshProcessesAsync() {
    if (InterlockedExchange(&procBusy, 1)) return;  // предыдущий сбор ещё идёт
    HANDLE h = CreateThread(nullptr, 0, procThread, nullptr, 0, nullptr);
    if (h) CloseHandle(h);
    else InterlockedExchange(&procBusy, 0);
}

struct CleanJob {
    bool del = false;
    std::wstring path;
    ULONGLONG cutoff = 0, bytes = 0;
    int cnt = 0;
};

static DWORD WINAPI cleanThread(LPVOID p) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    CleanJob* j = (CleanJob*)p;
    scanDir(j->path, j->cutoff, j->del, j->bytes, j->cnt);
    PostMessageW(hMain, WM_CLEANDONE, 0, (LPARAM)j);
    return 0;
}

static bool btnEnabled(int id) {
    if (id == B_KILL) return selPid != 0 && procIndex(selPid) >= 0;
    return true;
}

static void openModal(int kind, const std::wstring& title, const std::wstring& body, const std::wstring& ok,
                      const std::wstring& cancel, bool danger) {
    modal.kind = kind;
    modal.title = title;
    modal.body = body;
    modal.okText = ok;
    modal.cancelText = cancel;
    modal.danger = danger;
    modal.open = true;
    modal.a.speed = 14.0f;
    modal.a.set(1.0f);
    startAnim();
}

static void closeModal() {
    modal.open = false;
    modal.a.set(0.0f);
    startAnim();
}

static void startKill() {
    int idx = procIndex(selPid);
    if (idx < 0) {
        toast(L"Выберите процесс в списке");
        return;
    }
    const ProcInfo& p = procs[idx];
    if (p.pid == 0 || p.pid == 4 || p.pid == GetCurrentProcessId()) {
        toast(L"Этот процесс завершать нельзя (системный или сама программа)");
        return;
    }
    modal.pid = p.pid;
    modal.name = p.name;
    openModal(MK_KILL, L"Завершить процесс?",
              L"«" + p.name + fmt(L"» (PID %lu).\nНесохранённые данные в этом процессе будут потеряны.", (unsigned long)p.pid),
              L"Завершить", L"Отмена", true);
}

static void doKill(DWORD pid, const std::wstring& name) {
    HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
    if (!h) {
        toast(L"Недостаточно прав. Запустите SysMon от имени администратора");
        return;
    }
    BOOL ok = TerminateProcess(h, 1);
    CloseHandle(h);
    if (ok) toast(L"Процесс «" + name + L"» завершён");
    else toast(L"Не удалось завершить процесс");
    SetTimer(hMain, T_REFRESH, 400, nullptr);  // обновим список чуть позже, без пауз в интерфейсе
}

static void startCleanJob(bool del) {
    if (InterlockedExchange(&cleanBusy, 1)) {
        toast(L"Очистка уже выполняется");
        return;
    }
    CleanJob* j = new CleanJob();
    j->del = del;
    if (!tempInfo(j->path, j->cutoff)) {
        delete j;
        InterlockedExchange(&cleanBusy, 0);
        toast(L"Не удалось определить папку временных файлов");
        return;
    }
    toast(del ? L"Удаляю файлы…" : L"Сканирую временные файлы…");
    HANDLE h = CreateThread(nullptr, 0, cleanThread, j, 0, nullptr);
    if (h) {
        CloseHandle(h);
    } else {
        delete j;
        InterlockedExchange(&cleanBusy, 0);
        toast(L"Не удалось запустить очистку");
    }
}

static void startClean() { startCleanJob(false); }

static void onCleanDone(CleanJob* j) {
    InterlockedExchange(&cleanBusy, 0);
    if (!j) return;
    if (j->del) {
        toast(fmt(L"Удалено файлов: %d, освобождено %.1f МБ", j->cnt, (double)j->bytes / 1048576.0));
    } else if (j->cnt == 0) {
        toast(L"Временных файлов старше 7 дней нет");
    } else {
        openModal(MK_CLEAN, L"Очистить временные файлы?",
                  L"Папка: " + j->path + fmt(L"\nНайдено файлов старше 7 дней: %d (%.1f МБ).\nУдалить их?", j->cnt, (double)j->bytes / 1048576.0),
                  L"Удалить", L"Отмена", true);
    }
    delete j;
}

static void doClean() { startCleanJob(true); }

// ---------- 4. ОТЧЁТЫ ----------
static std::wstring svgPoints(const std::vector<double>& h) {
    std::wstring s;
    size_t n = h.size();
    for (size_t i = 0; i < n; ++i) {
        double x = n > 1 ? 640.0 * (double)i / (double)(n - 1) : 0.0;
        s += fmt(L"%.1f,%.1f ", x, 170.0 - 1.6 * h[i]);
    }
    return s;
}

static void saveReport() {
    wchar_t docs[MAX_PATH] = L"";
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, 0, docs)) || !docs[0]) {
        toast(L"Не удалось найти папку «Документы»");
        return;
    }
    std::wstring dir = std::wstring(docs) + L"\\SysMon";
    CreateDirectoryW(dir.c_str(), nullptr);
    SYSTEMTIME st;
    GetLocalTime(&st);
    std::wstring file = dir + fmt(L"\\sysmon_report_%04d%02d%02d_%02d%02d.html", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);

    const wchar_t* scoreColor = score >= 85 ? L"#10b981" : (score >= 60 ? L"#f59e0b" : L"#ef4444");
    std::wstring h;
    h += L"<!doctype html><html lang=\"ru\"><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
         L"<title>Отчёт SysMon</title><style>"
         L":root{--bg:#f1f4f9;--card:#fff;--tx:#182033;--dim:#667290;--ac:#3b6bf5;--ln:#e2e7f0}"
         L"@media(prefers-color-scheme:dark){:root{--bg:#0d1117;--card:#151b27;--tx:#e8ecf4;--dim:#8b95aa;--ac:#5b8cff;--ln:#273246}}"
         L"body{margin:0;background:var(--bg);color:var(--tx);font:16px/1.5 'Segoe UI',Arial,sans-serif}"
         L".w{max-width:780px;margin:0 auto;padding:28px 16px}h1{margin:0 0 4px;font-size:28px}"
         L".c{background:var(--card);border:1px solid var(--ln);border-radius:16px;padding:18px 20px;margin:14px 0}"
         L".s{font-size:54px;font-weight:700;line-height:1}.d{color:var(--dim);font-size:14px}"
         L"table{border-collapse:collapse;width:100%}td{padding:9px 0;border-bottom:1px solid var(--ln)}td:last-child{text-align:right;font-weight:600}"
         L".a{padding:8px 0 8px 12px;border-left:4px solid var(--ac);margin:10px 0}.a b{display:block}"
         L"</style><div class=\"w\"><h1>Отчёт SysMon</h1>";
    h += fmt(L"<div class=\"d\">%02d.%02d.%04d, %02d:%02d</div>", st.wDay, st.wMonth, st.wYear, st.wHour, st.wMinute);
    h += fmt(L"<div class=\"c\"><div class=\"d\">Оценка состояния</div><div class=\"s\" style=\"color:%ls\">%d<span class=\"d\"> / 100</span></div></div>",
             scoreColor, score);
    h += L"<div class=\"c\"><table>";
    h += fmt(L"<tr><td>Процессор</td><td>%.0f%%</td></tr>", M.cpu);
    h += fmt(L"<tr><td>Оперативная память (%.1f ГБ)</td><td>%.0f%%</td></tr>", M.totalGB, M.ram);
    h += fmt(L"<tr><td>Виртуальная память</td><td>%.0f%%</td></tr>", M.swap);
    h += L"<tr><td>Диск " + htmlEscape(M.diskName) + fmt(L"</td><td>%.0f%% (свободно %.1f ГБ)</td></tr>", M.disk, M.freeDiskGB);
    h += L"<tr><td>Время работы</td><td>" + htmlEscape(uptimeText()) + L"</td></tr></table></div>";
    h += L"<div class=\"c\"><h3 style=\"margin:0 0 6px\">Рекомендации</h3>";
    if (advices.empty()) h += L"<p>Проблем не обнаружено. Система работает нормально.</p>";
    for (size_t i = 0; i < advices.size(); ++i)
        h += L"<div class=\"a\"><b>" + htmlEscape(advices[i].title) + L"</b>" + htmlEscape(advices[i].text) + L"</div>";
    h += L"</div><div class=\"c\"><h3 style=\"margin:0 0 6px\">История нагрузки за последние секунды</h3>"
         L"<div class=\"d\">Синий — процессор, фиолетовый — память</div>"
         L"<svg viewBox=\"0 0 640 180\" style=\"width:100%;height:auto\"><g stroke=\"currentColor\" stroke-opacity=\".15\">"
         L"<line x1=\"0\" y1=\"10\" x2=\"640\" y2=\"10\"/><line x1=\"0\" y1=\"90\" x2=\"640\" y2=\"90\"/><line x1=\"0\" y1=\"170\" x2=\"640\" y2=\"170\"/></g>"
         L"<polyline fill=\"none\" stroke=\"#3b6bf5\" stroke-width=\"3\" stroke-linejoin=\"round\" points=\"" + svgPoints(histCpu) +
         L"\"/><polyline fill=\"none\" stroke=\"#8b5cf6\" stroke-width=\"3\" stroke-linejoin=\"round\" points=\"" + svgPoints(histRam) +
         L"\"/></svg></div>";
    h += L"<p class=\"d\">SysMon " + std::wstring(APP_VER) + L"</p></div></html>";

    {   // таблица процессов для Excel (разделитель — «;»)
        std::wstring csv = file.substr(0, file.size() - 5) + L".csv";
        std::wstring c = L"\uFEFFИмя;PID;ЦП %;Память МБ;Потоки\r\n";
        for (size_t i = 0; i < procs.size(); ++i)
            c += fmt(L"\"%ls\";%lu;%.1f;%.1f;%lu\r\n", procs[i].name.c_str(), (unsigned long)procs[i].pid, procs[i].cpu, (double)procs[i].mem / 1048576.0, (unsigned long)procs[i].threads);
        FILE* cf = _wfopen(csv.c_str(), L"wb");
        if (cf) {
            std::string u8 = toUtf8(c);
            fwrite(u8.data(), 1, u8.size(), cf);
            fclose(cf);
        }
    }
    FILE* f = _wfopen(file.c_str(), L"wb");
    if (!f) {
        toast(L"Не удалось сохранить отчёт");
        return;
    }
    std::string u = toUtf8(h);
    fwrite("\xEF\xBB\xBF", 1, 3, f);  // BOM для корректного открытия в любом браузере
    fwrite(u.data(), 1, u.size(), f);
    fclose(f);
    toast(L"Отчёт сохранён в «Документы\\SysMon»");
    ShellExecuteW(hMain, L"open", file.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// =====================================================================
//  ТЕМА, АНИМАЦИЯ
// =====================================================================
// Принцип экономии: окно перерисовывается ТОЛЬКО когда что-то реально изменилось, и только
// изменившиеся области. Как только все анимации закончились, таймер кадров выключается.
static float avgFrameMs = 0.0f;
static UINT curInterval = 0;
static bool dirtyFull = false;
static bool sizing = false;        // окно сейчас растягивают мышью — рисуем упрощённо
static bool wasMinimized = false;
static int slowPaints = 0;
static bool layerBuiltNow = false;

static void setTargets() {
    const double val[4] = {M.cpu, M.ram, M.swap, M.disk};
    for (int i = 0; i < 4; ++i) {
        aGauge[i].set((float)val[i]);
        aLevel[i].set((float)gLevel[i]);
    }
    aScore.set((float)score);
    aScoreLvl.set(score >= 85 ? 0.0f : (score >= 60 ? 1.0f : 2.0f));
}

static void invalidateR(const R& r) {
    RECT rc;
    rc.left = (LONG)std::floor(r.x);
    rc.top = (LONG)std::floor(r.y);
    rc.right = (LONG)std::ceil(r.right());
    rc.bottom = (LONG)std::ceil(r.bottom());
    InvalidateRect(hMain, &rc, FALSE);
}

static void markDirty(const R& r, float m) {
    if (r.w <= 0) return;
    invalidateR(R(r.x - m * S, r.y - m * S, r.w + 2 * m * S, r.h + 2 * m * S));
}

// всё, что меняется раз в секунду (процессы и шапка не затрагиваются)
static void markData() {
    for (int i = 0; i < 4; ++i) markDirty(rGauge[i], 2);
    markDirty(rScore, 2);
    markDirty(rChart, 2);
    markDirty(rAdv, 2);
}

static void snapAnims() {
    for (int i = 0; i < 4; ++i) {
        aGauge[i].v = aGauge[i].t;
        aLevel[i].v = aLevel[i].t;
    }
    aScore.v = aScore.t;
    aScoreLvl.v = aScoreLvl.t;
    aScroll.v = aScroll.t;
    themeA.v = themeA.t;
    modal.a.v = modal.a.t;
    aToast.v = aToast.t;
    for (int i = 0; i < B_COUNT; ++i) {
        aHov[i].v = aHov[i].t;
        aPress[i].v = aPress[i].t;
    }
    chartShift = 0;
    appearT = 1.0f;
}

// Компьютер слабый: отключаем плавные эффекты и тяжёлые кривые, остаётся лёгкая и быстрая версия.
static void enableLite() {
    if (liteMode()) return;
    liteMode() = true;
    snapAnims();
    InvalidateRect(hMain, nullptr, FALSE);
}

// Свёрнутое окно не должно занимать память и процессор
static void trimMemory() {
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
}

static void setEco(bool on) {  // «режим эффективности» Windows 10/11
    struct PTS { ULONG Version, ControlMask, StateMask; };
    typedef BOOL(WINAPI * Fn)(HANDLE, int, LPVOID, DWORD);
    Fn f = reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessInformation"));
    if (!f) return;
    PTS st = {1, 1, on ? 1u : 0u};
    f(GetCurrentProcess(), 4 /* ProcessPowerThrottling */, &st, sizeof(st));
}

static void toggleTheme() {
    darkMode = !darkMode;
    themeA.set(darkMode ? 1.0f : 0.0f);
    saveSettings();
    applyDwm();
    dirtyFull = true;
    startAnim();
}

static void onMetricsTick() {
    static int n = 0, tick = 0;
    sampleMetrics();
    checkAlerts();
    logHistory();
    if (!hMain || IsIconic(hMain)) {  // свёрнуты: копим историю, обновляем подсказку в трее, больше ничего
        if (trayOn && (++tick % 2 == 0)) trayTip();
        return;
    }
    diagnose();
    setTargets();
    if (advTab == 1) {
        sampleCores();
        sampleNet();
        samplePower();
    } else if (advTab == 2 && GetTickCount64() - autoLoadedAt > 15000) {
        loadAutostart();
    }
    if (++n % (liteMode() ? 8 : 5) == 0) refreshProcessesAsync();
    markData();
    startAnim();
}

static void setInterval(UINT ms) {
    if (ms == curInterval) return;
    curInterval = ms;
    SetTimer(hMain, T_ANIM, ms, nullptr);
}

static void startAnim() {
    if (animRunning || !hMain || IsIconic(hMain)) return;
    animRunning = true;
    lastTick = GetTickCount64();
    curInterval = 0;
    setInterval(16);
}

static void onAnimTick() {
    ULONGLONG now = GetTickCount64();
    float dt = (float)(now - lastTick) / 1000.0f;
    lastTick = now;
    if (dt > 0.1f) dt = 0.1f;
    if (dt < 0.001f) dt = 0.001f;
    bool data = false, ui = false;
    for (int i = 0; i < 4; ++i) {
        bool a1 = aGauge[i].step(dt);
        bool a2 = aLevel[i].step(dt);
        if (a1 || a2) {
            markDirty(rGauge[i], 2);
            data = true;
        }
    }
    bool s1 = aScore.step(dt), s2 = aScoreLvl.step(dt);
    if (s1 || s2) {
        markDirty(rScore, 2);
        data = true;
    }
    if (themeA.step(dt)) {
        dirtyFull = true;
        ui = true;
    }
    if (aScroll.step(dt)) {
        markDirty(rProcs, 2);
        ui = true;
    }
    if (modal.a.step(dt)) {
        dirtyFull = true;
        ui = true;
    }
    for (int i = 0; i < B_COUNT; ++i) {
        bool h = aHov[i].step(dt), p = aPress[i].step(dt);
        if ((h || p) && rBtn[i].w > 0) {
            markDirty(rBtn[i], 8);
            ui = true;
        }
    }
    if (chartShift > 0) {
        chartShift -= dt * 3.2f;  // сдвиг графика длится около 0,3 с, а не целую секунду
        if (chartShift < 0) chartShift = 0;
        markDirty(rChart, 2);
        data = true;
    }
    if (appearT < 1.0f) {
        appearT += dt * 2.4f;  // появление окна — около 0,4 с
        if (appearT > 1.0f) appearT = 1.0f;
        dirtyFull = true;
        ui = true;
    }
    {
        bool t1 = aTabInd.step(dt), t2 = aTabFade.step(dt), t3 = false;
        for (int i = 0; i < 24; ++i)
            if (aAuto[i].step(dt)) t3 = true;
        if (t1 || t2 || t3) {
            markDirty(rAdv, 2);
            ui = true;
        }
    }
    if (aToast.step(dt)) {
        markDirty(R(0, rFoot.y - 90 * S, rFoot.w, 120 * S), 0);
        ui = true;
    }
    if (dirtyFull) {
        InvalidateRect(hMain, nullptr, FALSE);
        dirtyFull = false;
    }
    if (IsIconic(hMain) || !(data || ui)) {  // всё закончилось — таймер выключаем, процессор отдыхает
        KillTimer(hMain, T_ANIM);
        animRunning = false;
        curInterval = 0;
        return;
    }
    // интерфейс (наведение, окна, тема) — до 60 кадров/с, данные (кольца, график) — 30, на слабых ПК — 25
    UINT want = liteMode() ? 40 : ((ui && avgFrameMs < 9.0f) ? 16 : 33);
    setInterval(want);
}

// =====================================================================
//  РАСКЛАДКА
// =====================================================================
static bool compact = false;  // низкое окно (ноутбуки 1366×768): карточки компактнее

static void layoutAll(int W, int H) {
    float m = 22 * S, gp = 14 * S;
    compact = (float)H < 640 * S;
    float headH = (compact ? 62 : 72) * S;
    float gaugeH = (compact ? 128 : 150) * S;
    float h2 = (compact ? 150 : 172) * S;
    float footH = 26 * S;
    // в высоких окнах лишнюю высоту отдаём карточкам «Состояние» и «График», остальное — спискам
    float surplus = (float)H - (headH + gaugeH + gp + h2 + gp + footH + 4 * S) - 230 * S;
    if (surplus > 0) {  // в высоком окне растут кольца и график, а не пустые строки списков
        gaugeH += std::min(surplus * 0.12f, 40 * S);
        h2 += std::min(surplus * 0.50f, 240 * S);
    }
    rHead = R(0, 0, (float)W, headH);
    float y = rHead.h;
    float cw = ((float)W - 2 * m - 3 * gp) / 4.0f;
    for (int i = 0; i < 4; ++i) rGauge[i] = R(m + (float)i * (cw + gp), y, cw, gaugeH);
    y += gaugeH + gp;
    float sw = std::max(300 * S, ((float)W - 2 * m - gp) * 0.34f);
    rScore = R(m, y, sw, h2);
    rChart = R(m + sw + gp, y, (float)W - 2 * m - sw - gp, h2);
    y += h2 + gp;
    float h3 = ((float)H - footH) - y - 4 * S;
    if (h3 < 150 * S) h3 = 150 * S;
    float pw = ((float)W - 2 * m - gp) * 0.58f;
    rProcs = R(m, y, pw, h3);
    rAdv = R(m + pw + gp, y, (float)W - 2 * m - pw - gp, h3);
    rFoot = R(0, (float)H - footH, (float)W, footH);
    {   // вкладки в правой нижней карточке
        float k = std::min(1.0f, (rAdv.w - 36 * S) / (300 * S)), tx = rAdv.x + 14 * S, wd[3] = {80 * S * k, 94 * S * k, 118 * S * k};
        for (int i = 0; i < 3; ++i) {
            rTab[i] = R(tx, rAdv.y + 10 * S, wd[i], 30 * S);
            tx += wd[i] + 4 * S;
        }
    }

    float bh = 36 * S, by = (rHead.h - bh) / 2;
    float xr = (float)W - m;
    rBtn[B_THEME] = R(xr - 56 * S, (rHead.h - 30 * S) / 2, 56 * S, 30 * S);
    xr -= 56 * S + 14 * S;
    rBtn[B_ABOUT] = R(xr - 110 * S, by, 110 * S, bh);
    xr -= 110 * S + 10 * S;
    rBtn[B_REPORT] = R(xr - 104 * S, by, 104 * S, bh);
    xr -= 104 * S + 10 * S;
    rBtn[B_CLEAN] = R(xr - 132 * S, by, 132 * S, bh);

    xr -= 132 * S + 10 * S;
    rBtn[B_ZOOM] = R(xr - 124 * S, by, 124 * S, bh);

    xr -= 124 * S + 10 * S;
    rBtn[B_OVL] = R(xr - 96 * S, by, 96 * S, bh);

    rBtn[B_KILL] = R(rProcs.right() - 16 * S - 112 * S, rProcs.y + 10 * S, 112 * S, 32 * S);
    rBtn[B_REFRESH] = R(rBtn[B_KILL].x - 8 * S - 32 * S, rProcs.y + 10 * S, 32 * S, 32 * S);
    rBtn[B_MOK] = R();
    rBtn[B_MCANCEL] = R();
    rPhead = R(rProcs.x + 16 * S, rProcs.y + 52 * S, rProcs.w - 32 * S, 24 * S);
    rPlist = R(rProcs.x, rPhead.bottom() + 2 * S, rProcs.w, rProcs.bottom() - rPhead.bottom() - 10 * S);
    rowH = 32 * S;
    float maxScroll = (float)procs.size() * rowH - rPlist.h;
    if (maxScroll < 0) maxScroll = 0;
    if (aScroll.t > maxScroll) aScroll.t = maxScroll;
    if (aScroll.t < 0) aScroll.t = 0;
    if (aScroll.v > maxScroll) aScroll.v = maxScroll;
}

static void setZoom(int step) {  // step: -1 меньше, +1 больше, 0 «Авто», 2 следующий по кругу
    const int n = (int)(sizeof(ZOOMS) / sizeof(ZOOMS[0]));
    int i = 0;
    for (int k = 0; k < n; ++k)
        if (ZOOMS[k] == uiZoom) i = k;
    if (step == 0) i = 0;
    else if (step == 2) i = (i + 1) % n;
    else if (i == 0) i = step > 0 ? 4 : 2;
    else i = std::max(1, std::min(n - 1, i + step));
    uiZoom = ZOOMS[i];
    std::wstring p = settingsPath(true);
    if (!p.empty()) WritePrivateProfileStringW(L"ui", L"zoom", fmt(L"%d", uiZoom).c_str(), p.c_str());
    RECT rc;
    GetClientRect(hMain, &rc);
    applyScale(rc.right, rc.bottom);
    aScroll.snap(0.0f);
    InvalidateRect(hMain, nullptr, FALSE);
}

static void ensureRowVisible(int idx) {
    float top = (float)idx * rowH, bottom = top + rowH;
    float maxScroll = (float)procs.size() * rowH - rPlist.h;
    if (maxScroll < 0) maxScroll = 0;
    float t = aScroll.t;
    if (top < t) t = top;
    if (bottom > t + rPlist.h) t = bottom - rPlist.h;
    if (t > maxScroll) t = maxScroll;
    if (t < 0) t = 0;
    aScroll.set(t);
}

// =====================================================================
//  ОТРИСОВКА
// =====================================================================
static bool cacheOn = false;  // true — фон и карточки берутся из готовых слоёв
static HDC curDC = nullptr;   // контекст текущей перерисовки: по нему узнаём, какие части окна реально обновляются

static bool vis(float x, float y, float w, float h) {
    if (!curDC) return true;
    RECT rc;
    rc.left = (LONG)std::floor(x);
    rc.top = (LONG)std::floor(y);
    rc.right = (LONG)std::ceil(x + w);
    rc.bottom = (LONG)std::ceil(y + h);
    return RectVisible(curDC, &rc) != FALSE;
}
static bool vis(const R& r) { return vis(r.x, r.y, r.w, r.h); }

static void drawCard(G::Graphics& g, const Theme& T, const R& r, float tv, bool shadow = true) {
    if (shadow) {
        float ss = 0.05f + 0.10f * tv;
        for (int k = 4; k >= 1; --k) {
            float o = (float)k * 2.2f * S;
            fillRR(g, r.x - o * 0.5f, r.y + o * 0.55f, r.w + o, r.h + o, 16 * S + o, col(0xFF000000, ss / (float)k));
        }
    }
    fillRR(g, r.x, r.y, r.w, r.h, 16 * S, col(T.card));
    strokeRR(g, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f, 16 * S, col(T.card2), 1.0f);
}

// цвет по уровню 0..2: акцент → предупреждение → ошибка
static void levelColors(const Theme& T, float lvl, u32& c1, u32& c2) {
    if (lvl <= 1.0f) {
        c1 = mixc(T.accent, T.warn, lvl);
        c2 = mixc(T.accent2, T.warn, lvl);
    } else {
        c1 = c2 = mixc(T.warn, T.bad, lvl - 1.0f);
    }
}

static u32 chipColor(const Theme& T, float lvl) {
    return lvl <= 1.0f ? mixc(T.good, T.warn, lvl) : mixc(T.warn, T.bad, lvl - 1.0f);
}

static void drawChip(G::Graphics& g, const Theme& T, float x, float y, const std::wstring& s, u32 c) {
    float w = textW(g, s, 11.5f * S, true) + 18 * S, h = 22 * S;
    bool hot = s == L"Критично";  // критичное состояние — сплошная инверсия
    fillRR(g, x, y, w, h, 0, col(c, hot ? 1.0f : (s == L"Внимание" ? 0.14f : 0.0f)));
    strokeRR(g, x, y, w, h, 0, col(c), 2.0f);
    text(g, s, x, y, w, h, 11.5f * S, true, hot ? T.card : c, 1);
    (void)T;
}

static void drawBtn(G::Graphics& g, const Theme& T, int id, const std::wstring& label, int style) {
    R r = rBtn[id];
    if (r.w <= 0) return;
    bool en = btnEnabled(id);
    float h = aHov[id].v, p = aPress[id].v;
    float inset = p * 1.5f * S;
    float x = r.x + inset, y = r.y - h * 1.0f * S + inset, w = r.w - 2 * inset, hh = r.h - 2 * inset;
    float al = en ? 1.0f : 0.38f;
    u32 txt = T.text;
    if (style == 0) {
        u32 c1 = mixc(T.accent, T.bg, h * 0.18f), c2 = c1;
        fillRRGrad(g, x, y, w, hh, 11 * S, c1, c2, al);
        txt = T.bg;
    } else if (style == 2) {
        fillRR(g, x, y, w, hh, 11 * S, col(mixc(T.bad, T.bg, h * 0.18f), al));
        txt = T.bg;
    } else {
        fillRR(g, x, y, w, hh, 11 * S, col(mixc(T.card2, T.dim, h * 0.15f), al));
        strokeRR(g, x + 0.5f, y + 0.5f, w - 1.0f, hh - 1.0f, 11 * S, col(mixc(T.line, T.accent, h * 0.6f), al), 1.0f);
    }
    if (id == B_REFRESH) {  // значок «обновить»
        float cx = x + w / 2, cy = y + hh / 2, rr = 6.5f * S;
        G::Pen pen(col(T.text, al), 1.8f * S);
        pen.SetStartCap(G::LineCapRound);
        pen.SetEndCap(G::LineCapRound);
        g.DrawArc(&pen, cx - rr, cy - rr, 2 * rr, 2 * rr, -40.0f, 280.0f);
        G::PointF tri[3] = {G::PointF(cx + rr * 0.95f, cy - rr * 0.95f), G::PointF(cx + rr * 0.95f + 4.2f * S, cy - rr * 0.35f),
                            G::PointF(cx + rr * 0.95f - 3.4f * S, cy - rr * 0.1f)};
        G::SolidBrush br(col(T.text, al));
        g.FillPolygon(&br, tri, 3);
    } else {
        text(g, label, x, y, w, hh, 13.0f * S, true, txt, 1, true, false, al);
    }
}

static void drawThemeSwitch(G::Graphics& g, const Theme& T, const R& r) {
    float t = themeA.v;
    float h = aHov[B_THEME].v;
    u32 track = mixc(mixc(0xFFCCCCCC, 0xFF333333, t), T.accent, h * 0.18f);
    fillRR(g, r.x, r.y, r.w, r.h, r.h / 2, col(track));
    float kr = r.h / 2 - 3.5f * S;
    float kx = r.x + r.h / 2 + t * (r.w - r.h), ky = r.y + r.h / 2;
    fillCircle(g, kx, ky, kr, col(T.bg));
    strokeRR(g, kx - kr, ky - kr, 2 * kr, 2 * kr, 0, col(T.text), 2.0f);
    float sunA = 1.0f - t, moonA = t;
    if (sunA > 0.01f) {  // солнце
        fillCircle(g, kx, ky, kr * 0.42f, col(T.text, sunA));
        for (int k = 0; k < 8; ++k) {
            float a = (float)k * 0.785398f;
            line(g, kx + std::cos(a) * kr * 0.62f, ky + std::sin(a) * kr * 0.62f, kx + std::cos(a) * kr * 0.82f,
                 ky + std::sin(a) * kr * 0.82f, col(T.text, sunA), 1.4f * S, true);
        }
    }
    if (moonA > 0.01f) {  // луна
        fillCircle(g, kx, ky, kr * 0.52f, col(T.text, moonA));
        fillCircle(g, kx + kr * 0.30f, ky - kr * 0.22f, kr * 0.44f, col(T.bg, moonA));
    }
    (void)T;
}

static void drawHeader(G::Graphics& g, const Theme& T) {
    float m = 22 * S, top = (rHead.h - 52 * S) / 2;
    drawBtn(g, T, B_OVL, L"Оверлей", 1);
    drawBtn(g, T, B_ZOOM, uiZoom ? fmt(L"Размер %d%%", uiZoom) : std::wstring(L"Размер: авто"), 1);
    logoMark(g, m, (rHead.h - 48 * S) / 2, 48 * S, T.accent, T.accent2, 1.0f, score >= 85 ? 0 : (score >= 60 ? 1 : 2));
    text(g, L"SysMon", m + 54 * S, top, 300 * S, 30 * S, 24 * S, true, T.text, 0, true);
    text(g, L"Мониторинг · диагностика · администрирование", m + 55 * S, top + 28 * S, 420 * S, 20 * S, 12.5f * S, false, T.dim, 0, true);
    // в широком окне пустое место в шапке занимают «чипы» с краткими сведениями о компьютере
    float x = m + 54 * S + textW(g, L"SysMon", 24 * S, true) + 16 * S, xmax = rBtn[B_OVL].x - 16 * S;
    std::wstring chips[3] = {SI.host, SI.os, fmt(L"%lu яд. · %.0f ГБ ОЗУ", (unsigned long)numCores, M.totalGB)};
    u32 cc[3] = {T.accent, T.accent2, T.dim};
    for (int i = 0; i < 3; ++i) {
        if (chips[i].empty()) continue;
        float w = textW(g, chips[i], 11.5f * S, true) + 18 * S;
        if (x + w > xmax) break;
        drawChip(g, T, x, top + 4 * S, chips[i], cc[i]);
        x += w + 8 * S;
    }
    drawBtn(g, T, B_CLEAN, L"Очистить temp", 1);
    drawBtn(g, T, B_REPORT, L"Отчёт HTML", 0);
    drawBtn(g, T, B_ABOUT, L"О программе", 1);
    drawThemeSwitch(g, T, rBtn[B_THEME]);
}

// маленький график истории — заполняет нижнюю часть карточки
static void sparkline(G::Graphics& g, const std::vector<double>& hv, const R& pr, u32 color) {
    size_t n = hv.size();
    if (n < 2) return;
    float stepX = pr.w / (float)(HISTORY_MAX - 1);
    std::vector<G::PointF> pts;
    pts.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        float x = pr.right() - (float)(n - 1 - i) * stepX;
        float y = pr.bottom() - clamp01((float)(hv[i] / 100.0)) * pr.h;
        pts.push_back(G::PointF(x, y));
    }
    G::GraphicsPath path;
    path.AddLines(&pts[0], (INT)n);
    path.AddLine(pts[n - 1].X, pts[n - 1].Y, pts[n - 1].X, pr.bottom());
    path.AddLine(pts[n - 1].X, pr.bottom(), pts[0].X, pr.bottom());
    path.CloseFigure();
    G::SolidBrush br(col(color, 0.14f));
    g.FillPath(&br, &path);
    G::Pen pen(col(color), 1.8f * S);
    pen.SetLineJoin(G::LineJoinRound);
    g.DrawLines(&pen, &pts[0], (INT)n);
}

static void drawGauge(G::Graphics& g, const Theme& T, int i) {
    const R& r = rGauge[i];
    if (!cacheOn) drawCard(g, T, r, themeA.v, false);
    std::wstring titles[4] = {L"Процессор", L"Оперативная память", L"Виртуальная память", L"Диск " + M.diskName};
    std::wstring caps[4] = {fmt(L"Логических ядер: %lu", (unsigned long)numCores), fmt(L"Всего %.1f ГБ", M.totalGB),
                            L"Выделено от лимита системы", fmt(L"Свободно %.0f ГБ", M.freeDiskGB)};
    bool strip = !compact;  // в обычном окне под кольцом есть полоса для мини-графика
    float lvl = aLevel[i].v;
    u32 c1, c2;
    levelColors(T, lvl, c1, c2);
    float rr = 36 * S, cx = r.x + 16 * S + rr + 4 * S, cy = strip ? r.y + 56 * S : r.y + r.h / 2;
    ring(g, cx, cy, rr - 5 * S, 9 * S, aGauge[i].v / 100.0f, mixc(T.line, T.card, 0.2f), c1, c2);
    text(g, fmt(L"%d%%", (int)(aGauge[i].v + 0.5f)), cx - rr, cy - 14 * S, 2 * rr, 28 * S, 17 * S, true, T.text, 1);
    float tx = r.x + 16 * S + 2 * rr + 18 * S, tw = r.right() - tx - 10 * S;
    float y0 = cy - 34 * S;
    text(g, titles[i], tx, y0, tw, 20 * S, 13.5f * S, true, T.text, 0);
    const wchar_t* st[3] = {L"Норма", L"Внимание", L"Критично"};
    drawChip(g, T, tx, y0 + 26 * S, st[gLevel[i]], chipColor(T, lvl));
    text(g, caps[i], tx, y0 + 54 * S, tw, 18 * S, 12 * S, false, T.dim, 0);
    if (strip) {
        R sp(r.x + 16 * S, r.y + 106 * S, r.w - 32 * S, r.h - 106 * S - 14 * S);
        if (i == 3) {  // диск: полоса «занято / свободно» с отметками порогов
            float bh = 8 * S, by = sp.y + 3 * S;
            fillRR(g, sp.x, by, sp.w, bh, bh / 2, col(T.card2));
            float fw = std::max(bh, sp.w * clamp01(aGauge[i].v / 100.0f));
            fillRRGrad(g, sp.x, by, fw, bh, bh / 2, c1, c2);
            for (int k = 0; k < 2; ++k) line(g, sp.x + sp.w * (float)(TH[3][k] / 100.0), by - 2 * S, sp.x + sp.w * (float)(TH[3][k] / 100.0), by + bh + 2 * S, col(T.dim, 0.7f), 1.0f);
            text(g, fmt(L"Занято %.0f из %.0f ГБ", M.diskTotalGB - M.freeDiskGB, M.diskTotalGB), sp.x, by + bh + 3 * S, sp.w, 16 * S, 11.5f * S, false, T.dim, 0);
        } else {
            sparkline(g, i == 0 ? histCpu : (i == 1 ? histRam : histSwap), sp, c1);
        }
    }
}

static void drawScore(G::Graphics& g, const Theme& T) {
    const R& r = rScore;
    if (!cacheOn) drawCard(g, T, r, themeA.v, false);
    text(g, L"Состояние системы", r.x + 18 * S, r.y + 12 * S, r.w - 36 * S, 20 * S, 13.5f * S, true, T.dim, 0);
    float rr = std::min(64 * S, (r.h - 52 * S) / 2);
    float cx = r.x + 20 * S + rr, cy = r.y + 38 * S + (r.h - 38 * S) / 2;
    u32 c1, c2;
    levelColors(T, aScoreLvl.v, c1, c2);
    ring(g, cx, cy, rr - 7 * S, 13 * S, aScore.v / 100.0f, mixc(T.line, T.card, 0.2f), c1, c2);
    text(g, fmt(L"%d", (int)(aScore.v + 0.5f)), cx - rr, cy - 26 * S, 2 * rr, 40 * S, 36 * S, true, T.text, 1);
    text(g, L"из 100", cx - rr, cy + 12 * S, 2 * rr, 18 * S, 11.5f * S, false, T.dim, 1);
    float tx = cx + rr + 20 * S;
    float colW = 150 * S, bx = tx + colW + 16 * S, bw = r.right() - bx - 18 * S;
    bool bars = bw > 150 * S;  // широкая карточка: справа показываем, насколько каждый показатель близок к порогам
    float tw = bars ? colW : r.right() - tx - 14 * S;
    const wchar_t* status = score >= 85 ? L"Отлично" : (score >= 60 ? L"Нормально" : L"Требуется внимание");
    u32 sc = chipColor(T, aScoreLvl.v);
    text(g, status, tx, cy - 44 * S, tw, 52 * S, (bars ? 17 : 21) * S, true, sc, 0, false, true);
    int issues = 0;
    for (size_t i = 0; i < advices.size(); ++i)
        if (advices[i].level > 0) ++issues;
    text(g, issues ? fmt(L"Замечаний: %d", issues) : std::wstring(L"Замечаний нет"), tx, cy + 12 * S, tw, 20 * S, 13 * S, false, T.text, 0);
    text(g, L"Работает: " + uptimeText(), tx, cy + 34 * S, tw, 20 * S, 12 * S, false, T.dim, 0);
    if (bars) {
        const wchar_t* nm[4] = {L"Процессор", L"ОЗУ", L"Виртуальная", L"Диск"};
        float rh = 27 * S, y = cy - 2 * rh + 2 * S, lw = 72 * S, vw = 40 * S, trk = bw - lw - vw - 8 * S;
        for (int i = 0; i < 4; ++i, y += rh) {
            float v = clamp01(aGauge[i].v / 100.0f), by = y + rh / 2 - 4 * S;
            u32 a1, a2;
            levelColors(T, aLevel[i].v, a1, a2);
            text(g, nm[i], bx, y, lw, rh, 12 * S, false, T.dim, 0);
            float x0 = bx + lw;
            fillRR(g, x0, by, trk, 8 * S, 4 * S, col(T.card2));
            fillRRGrad(g, x0, by, std::max(8 * S, trk * v), 8 * S, 4 * S, a1, a2);
            for (int k = 0; k < 2; ++k) line(g, x0 + trk * (float)(TH[i][k] / 100.0), by - 2 * S, x0 + trk * (float)(TH[i][k] / 100.0), by + 10 * S, col(T.dim, 0.7f), 1.0f);
            text(g, fmt(L"%d%%", (int)(aGauge[i].v + 0.5f)), x0 + trk + 6 * S, y, vw, rh, 12 * S, true, T.text, 2);
        }
    }
}

static void plotSeries(G::Graphics& g, const std::vector<double>& hv, const R& pr, u32 color, bool fill) {
    size_t n = hv.size();
    if (n < 2) return;
    float stepX = pr.w / (float)(HISTORY_MAX - 1);
    std::vector<G::PointF> pts;
    pts.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        float x = pr.right() - (float)(n - 1 - i) * stepX + chartShift * stepX;
        float y = pr.bottom() - (float)(hv[i] / 100.0) * pr.h;
        pts.push_back(G::PointF(x, y));
    }
    bool lite = liteMode();  // на слабых ПК — прямые отрезки и плоская заливка (в разы быстрее кривых и градиентов)
    if (fill) {
        G::GraphicsPath path;
        if (lite) path.AddLines(&pts[0], (INT)n);
        else path.AddCurve(&pts[0], (INT)n, 0.4f);
        path.AddLine(pts[n - 1].X, pts[n - 1].Y, pts[n - 1].X, pr.bottom());
        path.AddLine(pts[n - 1].X, pr.bottom(), pts[0].X, pr.bottom());
        path.CloseFigure();
        if (lite) {
            G::SolidBrush br(col(color, 0.14f));
            g.FillPath(&br, &path);
        } else {
            G::LinearGradientBrush br(G::PointF(0.0f, pr.y), G::PointF(0.0f, pr.bottom()), col(color, 0.32f), col(color, 0.0f));
            g.FillPath(&br, &path);
        }
    }
    G::Pen pen(col(color), 2.4f * S);
    pen.SetLineJoin(G::LineJoinRound);
    if (lite) g.DrawLines(&pen, &pts[0], (INT)n);
    else g.DrawCurve(&pen, &pts[0], (INT)n, 0.4f);
}

static void drawChart(G::Graphics& g, const Theme& T) {
    const R& r = rChart;
    if (!cacheOn) drawCard(g, T, r, themeA.v, false);
    text(g, L"Нагрузка за последние 90 секунд", r.x + 18 * S, r.y + 12 * S, 320 * S, 20 * S, 13.5f * S, true, T.dim, 0);
    float lx = r.right() - 18 * S;
    float w2 = textW(g, L"Память", 12 * S, false), w1 = textW(g, L"Процессор", 12 * S, false);
    lx -= w2;
    text(g, L"Память", lx, r.y + 12 * S, w2 + 4 * S, 20 * S, 12 * S, false, T.dim, 0);
    fillCircle(g, lx - 9 * S, r.y + 22 * S, 4 * S, col(T.accent2));
    lx -= 9 * S + 4 * S + 16 * S + w1;
    text(g, L"Процессор", lx, r.y + 12 * S, w1 + 4 * S, 20 * S, 12 * S, false, T.dim, 0);
    fillCircle(g, lx - 9 * S, r.y + 22 * S, 4 * S, col(T.accent));

    R pr(r.x + 44 * S, r.y + 46 * S, r.w - 44 * S - 18 * S, r.h - 46 * S - 18 * S);
    for (int k = 0; k <= 2; ++k) {
        float yy = pr.y + pr.h * (float)k / 2.0f;
        line(g, pr.x, yy, pr.right(), yy, col(T.card2), 1.0f);
        const wchar_t* lab[3] = {L"100", L"50", L"0"};
        text(g, lab[k], r.x + 10 * S, yy - 8 * S, 28 * S, 16 * S, 10.5f * S, false, T.dim, 2);
    }
    G::GraphicsState cs = g.Save();
    g.SetClip(G::RectF(pr.x, pr.y - 4 * S, pr.w, pr.h + 8 * S), G::CombineModeIntersect);
    plotSeries(g, histRam, pr, T.accent2, false);
    plotSeries(g, histCpu, pr, T.accent, true);
    g.Restore(cs);
}

static void drawProcs(G::Graphics& g, const Theme& T) {
    const R& r = rProcs;
    if (!cacheOn) drawCard(g, T, r, themeA.v, false);
    float colPid = rPhead.x + rPhead.w * 0.60f, colThr = rPhead.x + rPhead.w * 0.76f, colMem = rPhead.right();
    if (vis(r.x, r.y, r.w, rPlist.y - r.y)) {  // заголовок списка перерисовываем, только если он в обновляемой области
        text(g, L"Процессы", r.x + 18 * S, r.y + 10 * S, 140 * S, 32 * S, 15 * S, true, T.text, 0);
        float cw = textW(g, L"Процессы", 15 * S, true);
        drawChip(g, T, r.x + 18 * S + cw + 10 * S, r.y + 15 * S, fmt(L"%d", (int)procs.size()), T.accent);
        drawBtn(g, T, B_REFRESH, L"", 1);
        drawBtn(g, T, B_KILL, L"Завершить", 2);
        text(g, L"ИМЯ", rPhead.x + 12 * S, rPhead.y, 100 * S, rPhead.h, 10.5f * S, true, T.dim, 0);
        text(g, L"PID", colPid - 80 * S, rPhead.y, 80 * S, rPhead.h, 10.5f * S, true, T.dim, 2);
        text(g, L"ЦП", colThr - 80 * S, rPhead.y, 80 * S, rPhead.h, 10.5f * S, true, T.dim, 2);
        text(g, L"ПАМЯТЬ", colMem - 100 * S - 8 * S, rPhead.y, 100 * S, rPhead.h, 10.5f * S, true, T.dim, 2);
        line(g, rPhead.x, rPhead.bottom(), rPhead.right(), rPhead.bottom(), col(T.line), 1.0f);
    }

    G::GraphicsState cs = g.Save();
    g.SetClip(G::RectF(rPlist.x, rPlist.y, rPlist.w, rPlist.h), G::CombineModeIntersect);
    int n = (int)procs.size();
    int first = (int)(aScroll.v / rowH);
    if (first < 0) first = 0;
    for (int i = first; i < n; ++i) {
        float y = rPlist.y + (float)i * rowH - aScroll.v;
        if (y > rPlist.bottom()) break;
        if (!vis(rPlist.x, y, rPlist.w, rowH)) continue;  // строка не обновляется — не тратим время на текст
        const ProcInfo& p = procs[i];
        float rx = rPlist.x + 10 * S, rw = rPlist.w - 20 * S - 6 * S;
        if (p.pid == selPid) fillRR(g, rx, y + 1 * S, rw, rowH - 2 * S, 9 * S, col(T.accent, 0.20f));
        else if (i == hoverRow) fillRR(g, rx, y + 1 * S, rw, rowH - 2 * S, 9 * S, col(T.card2));
        float nameW = colPid - 90 * S - (rPhead.x + 12 * S);
        text(g, p.name, rPhead.x + 12 * S, y, nameW, rowH, 13 * S, false, T.text, 0);
        float frac = (float)((double)p.mem / (double)maxMem);
        fillRR(g, rPhead.x + 12 * S, y + rowH - 7 * S, std::max(2 * S, nameW * frac), 3 * S, 1.5f * S, col(T.accent, 0.55f));
        text(g, fmt(L"%lu", (unsigned long)p.pid), colPid - 80 * S, y, 80 * S, rowH, 12.5f * S, false, T.dim, 2);
        text(g, p.cpu >= 0.05 ? fmt(L"%.1f%%", p.cpu) : std::wstring(L"0"), colThr - 80 * S, y, 80 * S, rowH, 12.5f * S, false, p.cpu >= 10.0 ? T.warn : T.dim, 2);
        double mb = (double)p.mem / 1048576.0;
        text(g, mb >= 1024.0 ? fmt(L"%.1f ГБ", mb / 1024.0) : fmt(L"%.1f МБ", mb), colMem - 110 * S - 8 * S, y, 110 * S, rowH, 12.5f * S,
             true, T.text, 2);
    }
    float total = (float)n * rowH;
    if (total > rPlist.h) {  // полоса прокрутки
        float th = std::max(24 * S, rPlist.h * rPlist.h / total);
        float ty = rPlist.y + (rPlist.h - th) * (aScroll.v / (total - rPlist.h));
        fillRR(g, rPlist.right() - 8 * S, ty, 4 * S, th, 2 * S, col(T.dim, 0.5f));
    }
    g.Restore(cs);
}

static void sysRow(G::Graphics& g, const Theme& T, float x, float y, float w, const std::wstring& label, const std::wstring& val, float lw = 96 * S) {
    text(g, label, x, y, lw, 22 * S, 12 * S, false, T.dim, 0);
    text(g, val, x + lw + 4 * S, y, w - lw - 4 * S, 22 * S, 12 * S, true, T.text, 0);
}

static void miniSwitch(G::Graphics& g, const Theme& T, const R& r, float t) {
    u32 track = mixc(mixc(T.line, 0xFF888888, 0.3f), T.accent, t);
    fillRR(g, r.x, r.y, r.w, r.h, r.h / 2, col(track));
    fillCircle(g, r.x + r.h / 2 + t * (r.w - r.h), r.y + r.h / 2, r.h / 2 - 3 * S, col(T.bg));
}

static std::wstring rateText(double b) {
    if (b < 1024.0) return fmt(L"%.0f Б/с", b);
    if (b < 1048576.0) return fmt(L"%.0f КБ/с", b / 1024.0);
    return fmt(L"%.1f МБ/с", b / 1048576.0);
}

// переключатель вкладок с плавно «переезжающей» подсветкой
static void drawTabs(G::Graphics& g, const Theme& T) {
    const wchar_t* nm[3] = {L"Советы", L"Нагрузка", L"Автозагрузка"};
    float t = aTabInd.v < 0 ? 0 : (aTabInd.v > 2 ? 2 : aTabInd.v);
    int i0 = (int)t;
    if (i0 > 1) i0 = 1;
    float f = t - (float)i0;
    float px = rTab[i0].x + (rTab[i0 + 1].x - rTab[i0].x) * f, pw = rTab[i0].w + (rTab[i0 + 1].w - rTab[i0].w) * f;
    fillRR(g, px, rTab[0].y, pw, rTab[0].h, rTab[0].h / 2, col(T.accent, 0.16f));
    for (int i = 0; i < 3; ++i) {
        float prox = 1.0f - std::fabs(t - (float)i);
        text(g, nm[i], rTab[i].x, rTab[i].y, rTab[i].w, rTab[i].h, 12.5f * S, true, mixc(T.dim, T.accent, clamp01(prox)), 1);
    }
}

static void drawAdviceTab(G::Graphics& g, const Theme& T, float x, float y, float w, float bottom) {
    if (advices.empty()) {
        float cy = y + 20 * S;
        fillCircle(g, x + 20 * S, cy, 20 * S, col(T.good, 0.16f));
        G::Pen pen(col(T.good), 3.2f * S);
        pen.SetStartCap(G::LineCapRound);
        pen.SetEndCap(G::LineCapRound);
        pen.SetLineJoin(G::LineJoinRound);
        G::PointF ck[3] = {G::PointF(x + 11 * S, cy), G::PointF(x + 18 * S, cy + 7 * S), G::PointF(x + 30 * S, cy - 8 * S)};
        g.DrawLines(&pen, ck, 3);
        text(g, L"Всё в порядке", x + 52 * S, y + 1 * S, w - 52 * S, 20 * S, 14.5f * S, true, T.text, 0);
        text(g, L"Проблем не обнаружено", x + 52 * S, y + 21 * S, w - 52 * S, 18 * S, 12 * S, false, T.dim, 0);
        y += 52 * S;
    } else {
        size_t shown = 0;
        for (size_t i = 0; i < advices.size(); ++i) {
            const Advice& a = advices[i];
            float th = textH(g, a.text, w - 14 * S, 12 * S, false);
            float ih = 20 * S + th + 14 * S;
            if (y + ih > bottom && shown > 0) {
                text(g, fmt(L"…и ещё замечаний: %d", (int)(advices.size() - i)), x, y, w, 18 * S, 11.5f * S, false, T.dim, 0);
                y += 20 * S;
                break;
            }
            u32 c = a.level == 2 ? T.bad : (a.level == 1 ? T.warn : T.accent);
            fillRR(g, x, y + 2 * S, 4 * S, ih - 8 * S, 2 * S, col(c));
            text(g, a.title, x + 14 * S, y, w - 14 * S, 20 * S, 13 * S, true, c, 0);
            text(g, a.text, x + 14 * S, y + 20 * S, w - 14 * S, th + 4 * S, 12 * S, false, T.dim, 0, false, true);
            y += ih;
            ++shown;
        }
    }
    // Свободное место внизу занимают сведения о компьютере
    if (bottom - y >= 30 * S + 3 * 22 * S) {
        y += 4 * S;
        line(g, x, y, x + w, y, col(T.line), 1.0f);
        y += 10 * S;
        text(g, L"СИСТЕМА", x, y, w, 18 * S, 10.5f * S, true, T.dim, 0);
        y += 22 * S;
        struct Row {
            std::wstring k, v;
        };
        Row rows[7] = {{L"Компьютер", SI.host},
                       {L"Windows", SI.os},
                       {L"Процессор", SI.cpu},
                       {L"Ядра", fmt(L"%lu", (unsigned long)numCores)},
                       {L"Память", fmt(L"%.1f ГБ", M.totalGB)},
                       {L"Диск " + M.diskName, fmt(L"%.0f из %.0f ГБ свободно", M.freeDiskGB, M.diskTotalGB)},
                       {L"Работает", uptimeText()}};
        for (int k = 0; k < 7; ++k) {
            if (rows[k].v.empty()) continue;
            if (y + 22 * S > bottom) break;
            sysRow(g, T, x, y, w, rows[k].k, rows[k].v);
            y += 22 * S;
        }
    }
    // если внизу остаётся место, его занимает Пиксель с настроением по оценке
    if (bottom - y >= 120 * S) {
        float side = std::min(std::min(bottom - y - 44 * S, 144 * S), w);
        side = std::floor(side / 24.0f) * 24.0f;
        float my = y + (bottom - y - side - 26 * S) / 2;
        int mood = score >= 85 ? 0 : (score >= 60 ? 1 : 2);
        logoMark(g, x + (w - side) / 2, my, side, T.text, T.text, 1.0f, mood);
        const wchar_t* say[3] = {L"Пиксель: всё в порядке", L"Пиксель: есть замечания", L"Пиксель: нужна помощь"};
        text(g, say[mood], x, my + side + 6 * S, w, 20 * S, 13 * S, false, T.dim, 1);
    }
}

static void drawLoadTab(G::Graphics& g, const Theme& T, float x, float y, float w, float bottom) {
    sysRow(g, T, x, y, w, L"Сеть", L"приём " + rateText(netDown) + L" · отдача " + rateText(netUp), 54 * S);
    y += 22 * S;
    std::wstring pw = !hasBattery ? std::wstring(L"от сети") : (batPercent >= 0 ? fmt(L"батарея %d%%%ls", batPercent, onAC ? L" · подключено питание" : L"") : std::wstring(L"батарея"));
    sysRow(g, T, x, y, w, L"Питание", pw, 54 * S);
    y += 28 * S;
    if (bottom - y >= 44 * S) {
        line(g, x, y, x + w, y, col(T.line), 1.0f);
        y += 8 * S;
        text(g, L"ТОП ПО ПРОЦЕССОРУ", x, y, w, 18 * S, 10.5f * S, true, T.dim, 0);
        y += 22 * S;
        if (topCpu.empty()) {
            text(g, L"Пока ничего заметного — компьютер отдыхает", x, y, w, 20 * S, 12 * S, false, T.dim, 0);
            y += 24 * S;
        }
        for (size_t i = 0; i < topCpu.size() && y + 22 * S <= bottom; ++i, y += 22 * S) {
            const ProcInfo& p = topCpu[i];
            float v = clamp01((float)(p.cpu / 100.0));
            float barW = 64 * S, pctW = 46 * S;
            text(g, p.name, x, y, w - barW - pctW - 12 * S, 22 * S, 12 * S, false, T.text, 0);
            float bx = x + w - barW - pctW - 6 * S;
            fillRR(g, bx, y + 8 * S, barW, 6 * S, 3 * S, col(T.card2));
            fillRR(g, bx, y + 8 * S, std::max(6 * S, barW * std::min(1.0f, v * 2.0f)), 6 * S, 3 * S, col(p.cpu >= 25.0 ? T.warn : T.accent));
            text(g, fmt(L"%.1f%%", p.cpu), x + w - pctW, y, pctW, 22 * S, 12 * S, true, T.text, 2);
        }
    }
    if (coreCount > 0 && bottom - y >= 70 * S) {
        y += 4 * S;
        line(g, x, y, x + w, y, col(T.line), 1.0f);
        y += 8 * S;
        text(g, fmt(L"ЯДРА ПРОЦЕССОРА · %d", coreCount), x, y, w, 18 * S, 10.5f * S, true, T.dim, 0);
        y += 24 * S;
        int n = coreCount > 32 ? 32 : coreCount;
        float gap = 3 * S, bw = std::min(22 * S, (w - (float)(n - 1) * gap) / (float)n), bh = std::min(40 * S, bottom - y - 2 * S);
        if (bh > 12 * S)
            for (int i = 0; i < n; ++i) {
                float bx = x + (float)i * (bw + gap), v = clamp01((float)(coreLoad[i] / 100.0));
                fillRR(g, bx, y, bw, bh, std::min(3 * S, bw / 2), col(T.card2));
                u32 c = coreLoad[i] >= TH[0][1] ? T.bad : (coreLoad[i] >= TH[0][0] ? T.warn : T.good);
                float fh = std::max(2 * S, bh * v);
                fillRR(g, bx, y + bh - fh, bw, fh, std::min(3 * S, bw / 2), col(c));
            }
    }
}

static void drawAutoTab(G::Graphics& g, const Theme& T, float x, float y, float w, float bottom) {
    text(g, L"Запускаются вместе с Windows. Переключатель отключает запуск, не удаляя программу.", x, y, w, 34 * S, 11.5f * S, false, T.dim, 0, false, true);
    y += 40 * S;
    if (autoItems.empty()) {
        text(g, L"Записей автозагрузки не найдено", x, y, w, 22 * S, 12.5f * S, false, T.text, 0);
        return;
    }
    for (size_t i = 0; i < autoItems.size() && i < 24; ++i) {
        if (y + 34 * S > bottom) {
            text(g, fmt(L"…и ещё записей: %d", (int)(autoItems.size() - i)), x, y, w, 20 * S, 11.5f * S, false, T.dim, 0);
            break;
        }
        const AutoItem& it = autoItems[i];
        float sw = 56 * S;
        text(g, it.name, x, y, w - sw - 8 * S, 18 * S, 12.5f * S, true, T.text, 0);
        text(g, it.cmd, x, y + 17 * S, w - sw - 8 * S, 16 * S, 10.5f * S, false, T.dim, 0);
        if (!it.hklm) {
            rAutoSw[i] = R(x + w - 46 * S, y + 4 * S, 44 * S, 24 * S);
            miniSwitch(g, T, rAutoSw[i], aAuto[i].v);
        } else {
            text(g, L"для всех", x + w - sw - 4 * S, y + 6 * S, sw + 4 * S, 18 * S, 10.5f * S, false, T.dim, 2);
        }
        y += 36 * S;
    }
}

static void drawAdvice(G::Graphics& g, const Theme& T) {
    const R& r = rAdv;
    if (!cacheOn) drawCard(g, T, r, themeA.v, false);
    for (int i = 0; i < 24; ++i) rAutoSw[i] = R();
    drawTabs(g, T);
    float x = r.x + 18 * S, w = r.w - 36 * S, y = r.y + 54 * S, bottom = r.bottom() - 10 * S;
    G::GraphicsState cs = g.Save();
    g.SetClip(G::RectF(r.x, r.y + 46 * S, r.w, r.h - 52 * S), G::CombineModeIntersect);
    if (advTab == 0) drawAdviceTab(g, T, x, y, w, bottom);
    else if (advTab == 1) drawLoadTab(g, T, x, y, w, bottom);
    else drawAutoTab(g, T, x, y, w, bottom);
    if (aTabFade.v < 1.0f) {  // плавное проявление содержимого вкладки
        G::SolidBrush ov(col(T.card, 1.0f - aTabFade.v));
        g.FillRectangle(&ov, r.x, r.y + 46 * S, r.w, r.h - 46 * S);
    }
    g.Restore(cs);
}

static void setTab(int i) {
    if (i == advTab) return;
    advTab = i;
    aTabInd.set((float)i);
    aTabFade.v = 0.0f;
    aTabFade.set(1.0f);
    if (i == 1) {
        haveCore = false;
        sampleCores();
        sampleNet();
        samplePower();
    } else if (i == 2) {
        loadAutostart();
    }
    markDirty(rAdv, 2);
    startAnim();
}

// клики по вкладкам и переключателям автозагрузки
static bool advClick(float mx, float my) {
    if (!rAdv.in(mx, my) || modal.open) return false;
    for (int i = 0; i < 3; ++i)
        if (rTab[i].in(mx, my)) {
            setTab(i);
            return true;
        }
    if (advTab == 2)
        for (size_t i = 0; i < autoItems.size() && i < 24; ++i)
            if (rAutoSw[i].w > 0 && rAutoSw[i].in(mx, my)) {
                AutoItem& it = autoItems[i];
                bool want = !it.enabled;
                if (setAutoEnabled(it, want)) {
                    it.enabled = want;
                    aAuto[i].set(want ? 1.0f : 0.0f);
                    toast(it.name + (want ? L": запуск включён" : L": запуск отключён"));
                    startAnim();
                } else {
                    toast(L"Не удалось изменить запись");
                }
                markDirty(rAdv, 2);
                return true;
            }
    return false;
}

static void updateAdvHover(float mx, float my) {
    int ht = -1, ha = -1;
    if (!modal.open && rAdv.in(mx, my)) {
        for (int i = 0; i < 3; ++i)
            if (rTab[i].in(mx, my)) ht = i;
        if (advTab == 2)
            for (int i = 0; i < 24; ++i)
                if (rAutoSw[i].w > 0 && rAutoSw[i].in(mx, my)) ha = i;
    }
    hoverTab = ht;
    hoverAuto = ha;
}

static void drawFooter(G::Graphics& g, const Theme& T, int W) {
    float m = 22 * S;
    text(g, std::wstring(L"SysMon ") + APP_VER + L" · мониторинг и диагностика Windows", m, rFoot.y, (float)W * 0.5f, rFoot.h, 11.5f * S, false, T.dim, 0);
    text(g, L"Ctrl +/− — размер · T — тема · F5 — обновить · Del — завершить", (float)W * 0.5f, rFoot.y, (float)W * 0.5f - m, rFoot.h, 11.5f * S, false, T.dim, 2);
}

static void paintModal(G::Graphics& g, const Theme& T, int W, int H) {
    float a = modal.a.v;
    if (a <= 0.002f) return;
    G::SolidBrush ov(col(0xFF000000, 0.55f * a));
    g.FillRectangle(&ov, 0.0f, 0.0f, (float)W, (float)H);
    float pw = std::min(470 * S, (float)W - 40 * S);
    bool about = modal.kind == MK_ABOUT;
    float extra = about ? 78 * S : 0;
    float bodyH = textH(g, modal.body, pw - 52 * S, 13.5f * S, false);
    float ph = 26 * S + extra + 28 * S + 10 * S + bodyH + 26 * S + 40 * S + 22 * S;
    float cx = (float)W / 2, cy = (float)H / 2;
    R p(cx - pw / 2, cy - ph / 2, pw, ph);
    float sc = 0.94f + 0.06f * easeOut(a);
    g.TranslateTransform(cx, cy);
    g.ScaleTransform(sc, sc);
    g.TranslateTransform(-cx, -cy);
    for (int k = 5; k >= 1; --k) {
        float o = (float)k * 3 * S;
        fillRR(g, p.x - o * 0.5f, p.y + o * 0.6f, p.w + o, p.h + o, 18 * S + o, col(0xFF000000, 0.10f * a));
    }
    fillRR(g, p.x, p.y, p.w, p.h, 18 * S, col(T.card, a));
    strokeRR(g, p.x + 0.5f, p.y + 0.5f, p.w - 1.0f, p.h - 1.0f, 18 * S, col(T.line, a), 1.0f);
    float ty = p.y + 24 * S;
    if (about) {
        logoMark(g, p.x + (p.w - 56 * S) / 2, ty, 56 * S, T.accent, T.accent2, a);
        ty += 70 * S;
    }
    text(g, modal.title, p.x + 26 * S, ty, p.w - 52 * S, 28 * S, 18 * S, true, T.text, about ? 1 : 0, true, false, a);
    ty += 38 * S;
    text(g, modal.body, p.x + 26 * S, ty, p.w - 52 * S, bodyH + 6 * S, 13.5f * S, false, T.dim, about ? 1 : 0, false, true, a);
    float by = p.bottom() - 22 * S - 38 * S;
    float okW = 132 * S, cancelW = 112 * S;
    if (about) {
        rBtn[B_MOK] = R(p.x + (p.w - okW) / 2, by, okW, 38 * S);
        rBtn[B_MCANCEL] = R();
    } else {
        rBtn[B_MOK] = R(p.right() - 26 * S - okW, by, okW, 38 * S);
        rBtn[B_MCANCEL] = R(rBtn[B_MOK].x - 10 * S - cancelW, by, cancelW, 38 * S);
    }
    drawBtn(g, T, B_MOK, modal.okText, modal.danger ? 2 : 0);
    if (!about) drawBtn(g, T, B_MCANCEL, modal.cancelText, 1);
    g.ResetTransform();
}

static void paintToast(G::Graphics& g, int W, int H) {
    float a = aToast.v;
    if (a <= 0.01f || toastText.empty()) return;
    float tw = std::min(textW(g, toastText, 13 * S, true) + 48 * S, (float)W - 40 * S), th = 42 * S;
    float x = ((float)W - tw) / 2, y = (float)H - 26 * S - th - 16 * S + (1.0f - a) * 18 * S;
    for (int k = 3; k >= 1; --k) {
        float o = (float)k * 2.5f * S;
        fillRR(g, x - o * 0.5f, y + o * 0.6f, tw + o, th + o, th / 2 + o / 2, col(0xFF000000, 0.12f * a));
    }
    fillRR(g, x, y, tw, th, th / 2, col(0xFF0A0A0A, a));
    fillCircle(g, x + 20 * S, y + th / 2, 4.5f * S, col(0xFFFFFFFF, a));
    text(g, toastText, x + 32 * S, y, tw - 44 * S, th, 13 * S, true, 0xFFFFFFFF, 0, true, false, a);
}

static void drawBackdrop(G::Graphics& g, const Theme& T, int W, float tv, bool glows = true) {
    g.Clear(col(T.bg));
    if (!glows) return;
    float gl = 0.10f + 0.07f * tv;
    glow(g, (float)W * 0.12f, -40 * S, 420 * S, T.accent, gl);
    glow(g, (float)W * 0.92f, 40 * S, 380 * S, T.accent2, gl * 0.8f);
}

static void setupGraphics(G::Graphics& g) {
    g.SetSmoothingMode(G::SmoothingModeNone);
    g.SetTextRenderingHint(G::TextRenderingHintAntiAliasGridFit);
    g.SetPixelOffsetMode(G::PixelOffsetModeHalf);
}

// Готовые слои (фон + свечения + карточки с тенями) для светлой (0) и тёмной (1) темы.
// Строятся один раз на размер окна, дальше на каждом кадре копируются целиком.
static Back layer[2];
static long layerKey[2] = {0, 0};

static void buildLayer(int which, HDC ref, int W, int H) {
    long key = (long)W * 100003L + (long)H * 31L + (long)(S * 100.0f);
    if (layer[which].dc && layerKey[which] == key) return;
    layer[which].ensure(ref, W, H);
    layerKey[which] = key;
    layerBuiltNow = true;
    layoutAll(W, H);
    {
        G::Graphics g(layer[which].dc);
        setupGraphics(g);
        const Theme& T = which ? DARK : LIGHT;
        float tv = which ? 1.0f : 0.0f;
        drawBackdrop(g, T, W, tv);
        for (int i = 0; i < 4; ++i) drawCard(g, T, rGauge[i], tv);
        drawCard(g, T, rScore, tv);
        drawCard(g, T, rChart, tv);
        drawCard(g, T, rProcs, tv);
        drawCard(g, T, rAdv, tv);
    }
    GdiFlush();
}

static void blitLayers(HDC dst, int x, int y, int w, int h, HDC ref, int W, int H) {
    float t = clamp01(themeA.v);
    int base = t >= 0.5f ? 1 : 0;
    buildLayer(base, ref, W, H);
    BitBlt(dst, x, y, w, h, layer[base].dc, x, y, SRCCOPY);
    float other = base ? (1.0f - t) : t;
    if (other > 0.004f) {
        buildLayer(1 - base, ref, W, H);
        BLENDFUNCTION bf;
        bf.BlendOp = AC_SRC_OVER;
        bf.BlendFlags = 0;
        bf.SourceConstantAlpha = (BYTE)(other * 255.0f + 0.5f);
        bf.AlphaFormat = 0;
        AlphaBlend(dst, x, y, w, h, layer[1 - base].dc, x, y, w, h, bf);
    }
    GdiFlush();
}

static void paintAll(HDC hdc, G::Graphics& g, int W, int H, const R& dirty) {
    setupGraphics(g);
    curDC = hdc;
    Theme T = lerpTheme(LIGHT, DARK, clamp01(themeA.v));
    layoutAll(W, H);
    g.SetClip(G::RectF(dirty.x, dirty.y, dirty.w, dirty.h));
    if (!cacheOn) drawBackdrop(g, T, W, themeA.v, false);  // при растягивании окна — без дорогих свечений и теней
    if (vis(rHead)) drawHeader(g, T);
    for (int i = 0; i < 4; ++i)
        if (vis(rGauge[i])) drawGauge(g, T, i);
    if (vis(rScore)) drawScore(g, T);
    if (vis(rChart)) drawChart(g, T);
    if (vis(rProcs)) drawProcs(g, T);
    if (vis(rAdv)) drawAdvice(g, T);
    if (vis(rFoot)) drawFooter(g, T, W);
    if (appearT < 1.0f) {  // плавное появление окна: лёгкая «вуаль» цвета фона, а не пересчёт теней на каждом кадре
        G::SolidBrush ov(col(T.bg, 1.0f - easeOut(appearT)));
        g.FillRectangle(&ov, 0.0f, 0.0f, (float)W, (float)H);
    }
    paintModal(g, T, W, H);
    paintToast(g, W, H);
    curDC = nullptr;
}

// =====================================================================
//  ОКНО
// =====================================================================
static void rowInvalidate(int idx) {
    if (idx < 0 || idx >= (int)procs.size()) return;
    float y = rPlist.y + (float)idx * rowH - aScroll.v;
    if (y + rowH < rPlist.y || y > rPlist.bottom()) return;
    invalidateR(R(rPlist.x, y, rPlist.w, rowH));
}

static void updateHover(float mx, float my) {
    int oldHb = hoverBtn;
    int hb = -1;
    if (modal.open) {
        if (rBtn[B_MOK].in(mx, my)) hb = B_MOK;
        else if (rBtn[B_MCANCEL].in(mx, my)) hb = B_MCANCEL;
    } else {
        for (int id = 0; id < B_MOK; ++id)
            if (rBtn[id].in(mx, my) && btnEnabled(id)) {
                hb = id;
                break;
            }
    }
    hoverBtn = hb;
    for (int id = 0; id < B_COUNT; ++id) aHov[id].set(id == hb ? 1.0f : 0.0f);
    int oldRow = hoverRow;
    hoverRow = -1;
    if (!modal.open && rPlist.in(mx, my)) {
        int idx = (int)((my - rPlist.y + aScroll.v) / rowH);
        if (idx >= 0 && idx < (int)procs.size()) hoverRow = idx;
    }
    if (oldRow != hoverRow) {
        rowInvalidate(oldRow);
        rowInvalidate(hoverRow);
    }
    updateAdvHover(mx, my);
    if (oldHb != hb) startAnim();
}

static void activate(int id) {
    switch (id) {
        case B_THEME: toggleTheme(); break;
        case B_ZOOM: setZoom(2); break;
        case B_OVL: ovl::menu(hMain); break;
        case B_ABOUT:
            openModal(MK_ABOUT, std::wstring(L"SysMon ") + APP_VER,
                      L"Программа для мониторинга, диагностики и администрирования Windows.\n\nНе использует интернет и ничего не отправляет.\n\nC++17 · WinAPI · GDI+",
                      L"Закрыть", L"", false);
            break;
        case B_REPORT: saveReport(); break;
        case B_CLEAN: startClean(); break;
        case B_KILL: startKill(); break;
        case B_REFRESH:
            refreshProcessesAsync();  // в фоне, окно не «замирает»
            toast(L"Обновляю список процессов…");
            break;
        case B_MOK: {
            int k = modal.kind;
            DWORD pid = modal.pid;
            std::wstring name = modal.name;
            closeModal();
            if (k == MK_KILL) doKill(pid, name);
            else if (k == MK_CLEAN) doClean();
            break;
        }
        case B_MCANCEL: closeModal(); break;
    }
    InvalidateRect(hMain, nullptr, FALSE);
}

static void paintWindow(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc;
    GetClientRect(hwnd, &rc);
    int W = rc.right - rc.left, H = rc.bottom - rc.top;
    bool goLite = false;
    if (W > 0 && H > 0) {
        LARGE_INTEGER q0, q1, fq;
        QueryPerformanceFrequency(&fq);
        QueryPerformanceCounter(&q0);
        bool recreated = (!back.dc || back.w != W || back.h != H);
        back.ensure(hdc, W, H);
        RECT pr = ps.rcPaint;
        if (recreated || pr.right <= pr.left || pr.bottom <= pr.top) {
            pr.left = 0;
            pr.top = 0;
            pr.right = W;
            pr.bottom = H;
        }
        if (pr.left < 0) pr.left = 0;
        if (pr.top < 0) pr.top = 0;
        if (pr.right > W) pr.right = W;
        if (pr.bottom > H) pr.bottom = H;
        int dw = pr.right - pr.left, dh = pr.bottom - pr.top;
        R dirty((float)pr.left, (float)pr.top, (float)dw, (float)dh);
        layerBuiltNow = false;
        cacheOn = !sizing;
        if (cacheOn) blitLayers(back.dc, pr.left, pr.top, dw, dh, hdc, W, H);
        {
            G::Graphics g(back.dc);
            paintAll(hdc, g, W, H, dirty);
        }
        GdiFlush();
        BitBlt(hdc, pr.left, pr.top, dw, dh, back.dc, pr.left, pr.top, SRCCOPY);
        QueryPerformanceCounter(&q1);
        float ms = (float)((double)(q1.QuadPart - q0.QuadPart) * 1000.0 / (double)fq.QuadPart);
        avgFrameMs = avgFrameMs * 0.85f + ms * 0.15f;
        // Если кадры стабильно медленные — компьютер слабый, переходим в лёгкий режим (разовая сборка слоёв не считается)
        if (!layerBuiltNow && !sizing && !recreated) {
            if (ms > 33.0f) ++slowPaints;
            else if (ms < 15.0f && slowPaints > 0) --slowPaints;
            if (slowPaints >= 10 && !liteMode()) goLite = true;
        }
    }
    EndPaint(hwnd, &ps);
    if (goLite) enableLite();
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            hMain = hwnd;
            S = dpiS = dpiScale(hwnd);
            SYSTEM_INFO si;
            GetSystemInfo(&si);
            numCores = si.dwNumberOfProcessors;
            loadSettings();
            ovl::load(settingsPath(true));
            RegisterHotKey(hwnd, 77, MOD_CONTROL | MOD_SHIFT, 'O');
            loadSysInfo();
            themeA.snap(darkMode ? 1.0f : 0.0f);
            themeA.speed = 9.0f;
            for (int i = 0; i < 4; ++i) {
                aGauge[i].speed = 9.0f;
                aGauge[i].eps = 0.25f;  // разница в четверть процента глазом не видна — дальше не «доезжаем»
                aLevel[i].speed = 8.0f;
                aLevel[i].eps = 0.01f;
            }
            aScore.speed = 8.0f;
            aScore.eps = 0.25f;
            aScoreLvl.speed = 8.0f;
            aScoreLvl.eps = 0.01f;
            aScroll.speed = 16.0f;
            aScroll.eps = 0.4f;
            aTabInd.speed = 14.0f;
            aTabFade.speed = 14.0f;
            aTabFade.snap(1.0f);
            aTabFade.eps = 0.01f;
            for (int i = 0; i < 24; ++i) aAuto[i].speed = 16.0f;
            for (int i = 0; i < B_COUNT; ++i) {
                aHov[i].speed = 16.0f;
                aPress[i].speed = 30.0f;
            }
            applyDwm();
            sampleMetrics();
            diagnose();
            setTargets();
            // слабое железо (до 2 ядер или меньше ~4 ГБ ОЗУ) — сразу лёгкий режим; можно задать вручную: settings.ini, [ui] lite=0/1
            liteMode() = iniLite == 1 || (iniLite != 0 && (numCores <= 2 || M.totalGB < 4.6));
            appearT = liteMode() ? 1.0f : 0.0f;
            refreshProcessesAsync();
            SetTimer(hwnd, T_METRICS, 1000, nullptr);
            startAnim();
            return 0;
        }
        case WM_TIMER:
            if (wp == T_METRICS) onMetricsTick();
            else if (wp == T_ANIM) onAnimTick();
            else if (wp == T_REFRESH) {
                KillTimer(hwnd, T_REFRESH);
                refreshProcessesAsync();
            } else if (wp == T_TOAST) {
                KillTimer(hwnd, T_TOAST);
                aToast.set(0.0f);
                startAnim();
            }
            return 0;
        case WM_PROCS: {
            std::vector<ProcInfo>* v = (std::vector<ProcInfo>*)lp;
            if (v) {
                applyProcs(*v);
                delete v;
            }
            InterlockedExchange(&procBusy, 0);
            if (!IsIconic(hwnd)) markDirty(rProcs, 0);  // перерисовываем только список процессов
            return 0;
        }
        case WM_CLEANDONE:
            onCleanDone((CleanJob*)lp);
            return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: paintWindow(hwnd); return 0;
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) applyScale(LOWORD(lp), HIWORD(lp));
            if (wp == SIZE_MINIMIZED) {
                wasMinimized = true;
                KillTimer(hwnd, T_ANIM);
                animRunning = false;
                curInterval = 0;
                trimMemory();
                setEco(true);
                if (trayEnabled) {  // сворачиваем в трей: окно скрыто и ничего не рисуется
                    trayAdd();
                    trayTip();
                    ShowWindow(hwnd, SW_HIDE);
                }
            } else {
                if (wasMinimized) {  // вернулись из свёрнутого состояния: обновляем данные и показания
                    wasMinimized = false;
                    setEco(false);
                    trayRemove();
                    diagnose();
                    setTargets();
                    snapAnims();
                    refreshProcessesAsync();
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_TRAYICON:
            if (lp == WM_LBUTTONUP || lp == WM_LBUTTONDBLCLK) trayRestore();
            else if (lp == WM_RBUTTONUP) trayMenu();
            return 0;
        case WM_ENTERSIZEMOVE:
            sizing = true;
            return 0;
        case WM_EXITSIZEMOVE:
            sizing = false;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_GETMINMAXINFO: {
            MINMAXINFO* mm = (MINMAXINFO*)lp;
            RECT wa;
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
            mm->ptMinTrackSize.x = std::min((LONG)(900 * dpiS), (LONG)(wa.right - wa.left));  // не больше экрана
            mm->ptMinTrackSize.y = std::min((LONG)(600 * dpiS), (LONG)(wa.bottom - wa.top));
            return 0;
        }
        case WM_DPICHANGED: {
            S = dpiS = (float)HIWORD(wp) / 96.0f;
            RECT* sug = (RECT*)lp;
            SetWindowPos(hwnd, nullptr, sug->left, sug->top, sug->right - sug->left, sug->bottom - sug->top, SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!mouseTracked) {
                TRACKMOUSEEVENT tme;
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                tme.dwHoverTime = 0;
                TrackMouseEvent(&tme);
                mouseTracked = true;
            }
            updateHover((float)GET_X_LPARAM(lp), (float)GET_Y_LPARAM(lp));
            return 0;
        }
        case WM_MOUSELEAVE:
            mouseTracked = false;
            hoverBtn = -1;
            hoverRow = -1;
            for (int id = 0; id < B_COUNT; ++id) aHov[id].set(0.0f);
            startAnim();
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                SetCursor(LoadCursorW(nullptr, (hoverBtn >= 0 || hoverRow >= 0 || hoverTab >= 0 || hoverAuto >= 0) ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        case WM_LBUTTONDOWN: {
            float mx = (float)GET_X_LPARAM(lp), my = (float)GET_Y_LPARAM(lp);
            SetFocus(hwnd);
            if (modal.open) {
                if (rBtn[B_MOK].in(mx, my)) pressBtn = B_MOK;
                else if (rBtn[B_MCANCEL].in(mx, my)) pressBtn = B_MCANCEL;
            } else {
                for (int id = 0; id < B_MOK; ++id)
                    if (rBtn[id].in(mx, my) && btnEnabled(id)) {
                        pressBtn = id;
                        break;
                    }
                if (pressBtn < 0 && advClick(mx, my)) {
                    startAnim();
                    return 0;
                }
                if (pressBtn < 0 && rPlist.in(mx, my)) {
                    int idx = (int)((my - rPlist.y + aScroll.v) / rowH);
                    if (idx >= 0 && idx < (int)procs.size()) {
                        rowInvalidate(procIndex(selPid));
                        selPid = procs[idx].pid;
                        rowInvalidate(idx);
                    }
                }
            }
            if (pressBtn >= 0) {
                SetCapture(hwnd);
                aPress[pressBtn].set(1.0f);
            }
            startAnim();
            return 0;
        }
        case WM_LBUTTONUP: {
            float mx = (float)GET_X_LPARAM(lp), my = (float)GET_Y_LPARAM(lp);
            if (pressBtn >= 0) {
                int id = pressBtn;
                pressBtn = -1;
                ReleaseCapture();
                aPress[id].set(0.0f);
                if (rBtn[id].in(mx, my)) activate(id);
                startAnim();
            }
            return 0;
        }
        case WM_MOUSEWHEEL: {
            if (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL) {
                setZoom(GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1);
                return 0;
            }
            if (!modal.open) {
                float delta = (float)GET_WHEEL_DELTA_WPARAM(wp) / 120.0f;
                float maxScroll = (float)procs.size() * rowH - rPlist.h;
                if (maxScroll < 0) maxScroll = 0;
                float t = aScroll.t - delta * rowH * 3;
                if (t < 0) t = 0;
                if (t > maxScroll) t = maxScroll;
                aScroll.set(t);
                startAnim();
            }
            return 0;
        }
        case WM_KEYDOWN: {
            if (modal.open) {
                if (wp == VK_ESCAPE) closeModal();
                else if (wp == VK_RETURN && !modal.danger) activate(B_MOK);  // для опасных действий Enter не подтверждает
                return 0;
            }
            if (GetKeyState(VK_CONTROL) < 0) {
                if (wp == VK_OEM_PLUS || wp == VK_ADD) setZoom(1);
                else if (wp == VK_OEM_MINUS || wp == VK_SUBTRACT) setZoom(-1);
                else if (wp == '0' || wp == VK_NUMPAD0) setZoom(0);
                return 0;
            }
            if (wp == VK_F5) activate(B_REFRESH);
            else if (wp == VK_DELETE) startKill();
            else if (wp == 'T') toggleTheme();
            else if (wp == VK_DOWN || wp == VK_UP) {
                int idx = procIndex(selPid);
                idx += (wp == VK_DOWN) ? 1 : -1;
                if (idx < 0) idx = 0;
                if (idx >= (int)procs.size()) idx = (int)procs.size() - 1;
                if (idx >= 0) {
                    rowInvalidate(procIndex(selPid));
                    selPid = procs[idx].pid;
                    ensureRowVisible(idx);
                    rowInvalidate(idx);
                    startAnim();
                }
            }
            return 0;
        }
        case WM_HOTKEY:
            if (wp == 77) ovl::toggle();
            return 0;
        case WM_DESTROY:
            ovl::hide();
            UnregisterHotKey(hwnd, 77);
            KillTimer(hwnd, T_METRICS);
            KillTimer(hwnd, T_ANIM);
            KillTimer(hwnd, T_REFRESH);
            KillTimer(hwnd, T_TOAST);
            trayRemove();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nShow) {
    dpiAware();
    G::GdiplusStartupInput gsi;
    ULONG_PTR token = 0;
    G::GdiplusStartup(&token, &gsi, nullptr);

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    wc.hIconSm = wc.hIcon;
    wc.lpszClassName = L"SysMonWnd";
    RegisterClassExW(&wc);

    float s0 = dpiScale(nullptr);
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);  // рабочая область без панели задач
    int aw = wa.right - wa.left, ah = wa.bottom - wa.top;
    int ww = std::min(std::max((int)(1160 * s0), aw * 4 / 5), aw), wh = std::min(std::max((int)(800 * s0), ah * 9 / 10), ah);  // на маленьких экранах окно не вылезает за края
    int px = wa.left + (aw - ww) / 2, py = wa.top + (ah - wh) / 2;
    HWND hwnd = CreateWindowExW(0, L"SysMonWnd", L"SysMon — мониторинг и администрирование", WS_OVERLAPPEDWINDOW, px, py, ww, wh, nullptr,
                                nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    ShowWindow(hwnd, nShow);
    UpdateWindow(hwnd);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    back.release();
    layer[0].release();
    layer[1].release();
    fonts().freeAll();
    G::GdiplusShutdown(token);
    return (int)m.wParam;
}
