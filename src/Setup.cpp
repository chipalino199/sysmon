// SysMon_Setup — установщик и деинсталлятор SysMon с анимированным интерфейсом.
//
// Один exe-файл: программа SysMon.exe и инструкция вшиты как ресурсы (см. Setup.rc).
// Ставит программу для текущего пользователя (права администратора не нужны),
// создаёт ярлыки, регистрирует удаление в «Параметры → Приложения».
// Запуск с ключом /uninstall — режим удаления (так его запускает запись в «Приложениях»).
//
// Как устроена плавность:
//  * кадры строятся по собственному таймеру с точностью 1 мс (а не WM_TIMER с шагом ~16 мс),
//    поэтому интервалы между кадрами одинаковые;
//  * переходы между страницами считаются по времени (а не «догонялкой»), с одной кривой сглаживания;
//  * неподвижный фон и боковая панель рисуются один раз в память, на кадре только копируются;
//  * установка выполняется в отдельном потоке, поэтому проверка файлов антивирусом
//    или медленный диск не останавливают анимацию.

#include "ui_kit.h"
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#ifdef _MSC_VER
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")
#endif

using namespace ui;

static const wchar_t* APP_NAME = L"SysMon";
static const wchar_t* APP_VER = L"2.0";
static const wchar_t* UNINST_KEY = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\SysMon";

enum { IDR_EXE = 101, IDR_GUIDE = 102 };
enum Page { P_WELCOME, P_GUIDE, P_OPTIONS, P_INSTALL, P_DONE, P_ERROR, P_UCONFIRM, P_UWORK, P_UDONE };
enum { BN_BACK, BN_NEXT, BN_BROWSE, BN_COUNT };
enum { TG_DESK, TG_START, TG_LAUNCH, TG_SETTINGS, TG_COUNT };

static const float SIDE_W = 232.0f;
static const float TRANS_DUR = 0.42f;      // длительность перехода между страницами, с
static const DWORD MIN_STEP_MS = 380;      // шаг установки не короче — чтобы прогресс был плавным и читаемым

// ---------- состояние ----------
static HWND hMain = nullptr;
static Back back, bgLayer;
static Sprite glowA, glowB;
static int layerW = 0, layerH = 0;
static float layerS = 0.0f;
static float S = 1.0f;

// Мастер увеличивается на больших экранах и уменьшается, если не помещается на маленьком
static float fitScale(float dpi) {
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    float fit = std::min((wa.right - wa.left) / 820.0f, (wa.bottom - wa.top) / 590.0f) / dpi;
    float z = std::max(1.0f, std::min(1.6f, fit * 0.7f));
    return dpi * std::min(z, fit);
}
static bool dark = true;
static bool uninstallMode = false;
static Page page = P_WELCOME, prevPage = P_WELCOME;
static float transStart = -10.0f, pageStart = 0.0f;
static std::wstring installDir, errorText;
static std::wstring selfPath;
static R btnR[BN_COUNT];
static Anim hovA[BN_COUNT], pressA[BN_COUNT], visA[BN_COUNT], tgA[TG_COUNT];
static R tgR[TG_COUNT];
static bool tgOn[TG_COUNT] = {true, true, true, true};
static int hoverBtn = -1, pressBtn = -1, hoverTg = -1;
static bool tracked = false;
static bool launched = false;
static unsigned long sizeKB = 0;

// ---------- время ----------
static double qpcFreq = 1.0;
static double qpcStart = 0.0;
static double qpcNow() {
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / qpcFreq;
}
static float nowSec() { return (float)(qpcNow() - qpcStart); }

// =====================================================================
//  УСТАНОВКА / УДАЛЕНИЕ (системная часть)
// =====================================================================
static bool writeRes(int id, const std::wstring& path) {
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), (LPCWSTR)RT_RCDATA);
    if (!r) return false;
    HGLOBAL h = LoadResource(nullptr, r);
    if (!h) return false;
    const void* d = LockResource(h);
    DWORD sz = SizeofResource(nullptr, r);
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    BOOL ok = WriteFile(f, d, sz, &wr, nullptr);
    CloseHandle(f);
    return ok && wr == sz;
}

static unsigned long resSizeKB(int id) {
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), (LPCWSTR)RT_RCDATA);
    return r ? (SizeofResource(nullptr, r) + 1023) / 1024 : 0;
}

static bool makeDirs(const std::wstring& p) {
    for (size_t i = 3; i <= p.size(); ++i) {
        if (i == p.size() || p[i] == L'\\') CreateDirectoryW(p.substr(0, i).c_str(), nullptr);
    }
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static std::wstring knownFolder(int csidl) {
    wchar_t p[MAX_PATH] = L"";
    if (SUCCEEDED(SHGetFolderPathW(nullptr, csidl, nullptr, 0, p))) return p;
    return L"";
}

static bool makeLink(const std::wstring& lnk, const std::wstring& target, const std::wstring& args, const std::wstring& desc) {
    IShellLinkW* psl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&psl)) || !psl) return false;
    psl->SetPath(target.c_str());
    psl->SetArguments(args.c_str());
    psl->SetDescription(desc.c_str());
    psl->SetIconLocation(target.c_str(), 0);
    size_t sl = target.find_last_of(L'\\');
    if (sl != std::wstring::npos) psl->SetWorkingDirectory(target.substr(0, sl).c_str());
    bool ok = false;
    IPersistFile* ppf = nullptr;
    if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, (void**)&ppf)) && ppf) {
        ok = SUCCEEDED(ppf->Save(lnk.c_str(), TRUE));
        ppf->Release();
    }
    psl->Release();
    return ok;
}

static void regStr(HKEY k, const wchar_t* name, const std::wstring& v) {
    RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
}

static std::wstring startMenuDir() { return knownFolder(CSIDL_PROGRAMS) + L"\\SysMon"; }

// шаги установки; возвращают false и заполняют errorText при ошибке (выполняются в рабочем потоке)
static bool stepPrepare() {
    if (!makeDirs(installDir)) {
        errorText = L"Не удалось создать папку:\n" + installDir;
        return false;
    }
    return true;
}
static bool stepExe() {
    if (!writeRes(IDR_EXE, installDir + L"\\SysMon.exe")) {
        errorText = L"Не удалось записать SysMon.exe.\nЕсли программа запущена, закройте её и повторите установку.";
        return false;
    }
    return true;
}
static bool stepGuide() {
    writeRes(IDR_GUIDE, installDir + L"\\Guide_ru.txt");  // инструкция не критична
    return true;
}
static bool stepUninstaller() {
    if (!CopyFileW(selfPath.c_str(), (installDir + L"\\uninstall.exe").c_str(), FALSE)) {
        errorText = L"Не удалось создать программу удаления.";
        return false;
    }
    return true;
}
static bool stepLinks() {
    std::wstring exe = installDir + L"\\SysMon.exe";
    if (tgOn[TG_START]) {
        std::wstring dir = startMenuDir();
        CreateDirectoryW(dir.c_str(), nullptr);
        makeLink(dir + L"\\SysMon.lnk", exe, L"", L"SysMon — мониторинг и администрирование");
        makeLink(dir + L"\\Удалить SysMon.lnk", installDir + L"\\uninstall.exe", L"/uninstall", L"Удалить SysMon");
        makeLink(dir + L"\\Инструкция SysMon.lnk", installDir + L"\\Guide_ru.txt", L"", L"Инструкция пользователя");
    }
    if (tgOn[TG_DESK]) {
        std::wstring d = knownFolder(CSIDL_DESKTOPDIRECTORY);
        if (!d.empty()) makeLink(d + L"\\SysMon.lnk", exe, L"", L"SysMon — мониторинг и администрирование");
    }
    return true;
}
static bool stepRegister() {
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, UNINST_KEY, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return true;
    regStr(k, L"DisplayName", L"SysMon — мониторинг и администрирование");
    regStr(k, L"DisplayVersion", APP_VER);
    regStr(k, L"Publisher", L"SysMon");
    regStr(k, L"InstallLocation", installDir);
    regStr(k, L"DisplayIcon", installDir + L"\\SysMon.exe");
    regStr(k, L"UninstallString", L"\"" + installDir + L"\\uninstall.exe\" /uninstall");
    DWORD one = 1, kb = sizeKB;
    RegSetValueExW(k, L"NoModify", 0, REG_DWORD, (const BYTE*)&one, sizeof(one));
    RegSetValueExW(k, L"NoRepair", 0, REG_DWORD, (const BYTE*)&one, sizeof(one));
    RegSetValueExW(k, L"EstimatedSize", 0, REG_DWORD, (const BYTE*)&kb, sizeof(kb));
    RegCloseKey(k);
    return true;
}

struct Step {
    const wchar_t* label;
    bool (*fn)();
};
static const Step INSTALL_STEPS[] = {{L"Подготовка папки", stepPrepare},
                                     {L"Копирование SysMon", stepExe},
                                     {L"Копирование инструкции", stepGuide},
                                     {L"Создание программы удаления", stepUninstaller},
                                     {L"Создание ярлыков", stepLinks},
                                     {L"Регистрация в системе", stepRegister}};
static const int INSTALL_N = 6;

static bool uStepLinks() {
    DeleteFileW((knownFolder(CSIDL_DESKTOPDIRECTORY) + L"\\SysMon.lnk").c_str());
    std::wstring dir = startMenuDir();
    DeleteFileW((dir + L"\\SysMon.lnk").c_str());
    DeleteFileW((dir + L"\\Удалить SysMon.lnk").c_str());
    DeleteFileW((dir + L"\\Инструкция SysMon.lnk").c_str());
    RemoveDirectoryW(dir.c_str());
    return true;
}
static bool uStepFiles() {
    DeleteFileW((installDir + L"\\SysMon.exe").c_str());
    DeleteFileW((installDir + L"\\Guide_ru.txt").c_str());
    return true;
}
static bool uStepSettings() {
    if (tgOn[TG_SETTINGS]) {
        wchar_t ap[MAX_PATH] = L"";
        if (GetEnvironmentVariableW(L"APPDATA", ap, MAX_PATH)) {
            std::wstring d = std::wstring(ap) + L"\\SysMon";
            DeleteFileW((d + L"\\settings.ini").c_str());
            RemoveDirectoryW(d.c_str());
        }
    }
    return true;
}
static bool uStepRegistry() {
    RegDeleteKeyW(HKEY_CURRENT_USER, UNINST_KEY);
    return true;
}
static const Step UNINSTALL_STEPS[] = {{L"Удаление ярлыков", uStepLinks},
                                       {L"Удаление файлов", uStepFiles},
                                       {L"Очистка настроек", uStepSettings},
                                       {L"Удаление записи о программе", uStepRegistry}};
static const int UNINSTALL_N = 4;

// после выхода из программы удаления стираем её папку
static void scheduleSelfDelete() {
    std::wstring cmd = L"cmd.exe /c ping 127.0.0.1 -n 3 >nul & rmdir /s /q \"" + installDir + L"\"";
    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));
    std::wstring c = cmd;
    if (CreateProcessW(nullptr, &c[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

// =====================================================================
//  РАБОЧИЙ ПОТОК (установка / удаление идут отдельно от интерфейса)
// =====================================================================
static struct {
    volatile LONG done, state, cur;  // state: 0 — идёт, 2 — готово, 3 — ошибка
    bool un;
} job;
static float shownProg = 0.0f, lastDoneT = 0.0f, finishT = 0.0f;
static LONG lastDone = 0;
static bool finishing = false;

static DWORD WINAPI workerProc(LPVOID) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);  // для создания ярлыков
    bool un = job.un;
    const Step* steps = un ? UNINSTALL_STEPS : INSTALL_STEPS;
    int n = un ? UNINSTALL_N : INSTALL_N;
    for (int i = 0; i < n; ++i) {
        InterlockedExchange(&job.cur, i);
        ULONGLONG st = GetTickCount64();
        if (!steps[i].fn()) {
            InterlockedExchange(&job.state, 3);
            CoUninitialize();
            return 0;
        }
        ULONGLONG el = GetTickCount64() - st;
        if (el < MIN_STEP_MS) Sleep((DWORD)(MIN_STEP_MS - el));
        InterlockedExchange(&job.done, i + 1);
    }
    InterlockedExchange(&job.state, 2);
    CoUninitialize();
    return 0;
}

static void startWork(bool un) {
    job.done = job.state = job.cur = 0;
    job.un = un;
    shownProg = 0.0f;
    lastDone = 0;
    lastDoneT = nowSec();
    finishing = false;
    HANDLE h = CreateThread(nullptr, 0, workerProc, nullptr, 0, nullptr);
    if (h) {
        CloseHandle(h);
    } else {
        errorText = L"Не удалось запустить установку.";
        InterlockedExchange(&job.state, 3);
    }
}

// =====================================================================
//  ПЕРЕХОДЫ
// =====================================================================
static float transP() { return clamp01((nowSec() - transStart) / TRANS_DUR); }
static bool inTrans() { return prevPage != page && transP() < 1.0f; }

static void goPage(Page p) {
    if (p == page) return;
    prevPage = page;
    page = p;
    transStart = nowSec();
    pageStart = transStart + 0.12f;  // содержимое новой страницы начинает появляться чуть позже
    if (p == P_INSTALL || p == P_UWORK) startWork(p == P_UWORK);
}

static void browse() {
    BROWSEINFOW bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.hwndOwner = hMain;
    bi.lpszTitle = L"Выберите папку, внутри которой будет создана папка SysMon";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return;
    wchar_t p[MAX_PATH] = L"";
    if (SHGetPathFromIDListW(pidl, p)) {
        std::wstring s = p;
        while (!s.empty() && s[s.size() - 1] == L'\\') s.erase(s.size() - 1);
        size_t n = s.size();
        bool has = n >= 6 && _wcsicmp(s.c_str() + n - 6, L"SysMon") == 0;
        installDir = has ? s : s + L"\\SysMon";
    }
    CoTaskMemFree(pidl);
}

static void next() {
    switch (page) {
        case P_WELCOME: goPage(P_GUIDE); break;
        case P_GUIDE: goPage(P_OPTIONS); break;
        case P_OPTIONS: goPage(P_INSTALL); break;
        case P_DONE:
            if (tgOn[TG_LAUNCH] && !launched) {
                launched = true;
                ShellExecuteW(hMain, L"open", (installDir + L"\\SysMon.exe").c_str(), nullptr, installDir.c_str(), SW_SHOWNORMAL);
            }
            DestroyWindow(hMain);
            break;
        case P_ERROR:
        case P_UDONE: DestroyWindow(hMain); break;
        case P_UCONFIRM: goPage(P_UWORK); break;
        default: break;
    }
}

static void back_() {
    switch (page) {
        case P_GUIDE: goPage(P_WELCOME); break;
        case P_OPTIONS: goPage(P_GUIDE); break;
        case P_ERROR: goPage(P_OPTIONS); break;
        case P_UCONFIRM: DestroyWindow(hMain); break;
        default: break;
    }
}

// какие кнопки нужны на текущей странице (плавно появляются и исчезают)
static bool btnWanted(int id) {
    switch (page) {
        case P_WELCOME: return id == BN_NEXT;
        case P_GUIDE: return id != BN_BROWSE;
        case P_OPTIONS: return true;
        case P_DONE: return id == BN_NEXT;
        case P_ERROR: return id != BN_BROWSE;
        case P_UCONFIRM: return id != BN_BROWSE;
        case P_UDONE: return id == BN_NEXT;
        default: return false;
    }
}

static const wchar_t* nextLabel() {
    switch (page) {
        case P_WELCOME:
        case P_GUIDE: return L"Далее";
        case P_OPTIONS: return L"Установить";
        case P_DONE: return L"Готово";
        case P_ERROR:
        case P_UDONE: return L"Закрыть";
        case P_UCONFIRM: return L"Удалить";
        default: return L"";
    }
}
static const wchar_t* backLabel() { return page == P_UCONFIRM ? L"Отмена" : L"Назад"; }

// =====================================================================
//  ПОКАДРОВЫЙ РАСЧЁТ
// =====================================================================
static void tickWork(float dt) {
    if (page != P_INSTALL && page != P_UWORK) return;
    bool un = page == P_UWORK;
    int n = un ? UNINSTALL_N : INSTALL_N;
    LONG done = job.done, st = job.state;
    if (done != lastDone) {
        lastDone = done;
        lastDoneT = nowSec();
    }
    // прогресс идёт непрерывно: пока выполняется шаг, кольцо плавно ползёт к его концу
    float frac = std::min(0.92f, clamp01((nowSec() - lastDoneT) / ((float)MIN_STEP_MS / 1000.0f)));
    float target = st == 2 ? 1.0f : std::min(1.0f, ((float)done + (done < n ? frac : 0.0f)) / (float)n);
    float k = 1.0f - std::exp(-6.0f * dt), before = shownProg;
    shownProg += (target - shownProg) * k;
    if (shownProg < before) shownProg = before;
    if (st == 3) {
        goPage(P_ERROR);
        return;
    }
    if (st == 2 && shownProg > 0.992f && !finishing) {
        finishing = true;
        finishT = nowSec();
    }
    if (finishing && nowSec() - finishT > 0.30f) goPage(un ? P_UDONE : P_DONE);
}

static void tickFrame(float dt) {
    if (prevPage != page && transP() >= 1.0f) prevPage = page;
    for (int i = 0; i < BN_COUNT; ++i) {
        visA[i].set(btnWanted(i) ? 1.0f : 0.0f);
        visA[i].step(dt);
        hovA[i].step(dt);
        pressA[i].step(dt);
    }
    for (int i = 0; i < TG_COUNT; ++i) tgA[i].step(dt);
    tickWork(dt);
}

// кадры нужны чаще (60/с), когда на экране что-то движется; в покое хватает 30/с
static bool busyNow() {
    if (prevPage != page) return true;
    if (nowSec() - pageStart < 1.8f) return true;
    if (page == P_INSTALL || page == P_UWORK) return true;
    for (int i = 0; i < BN_COUNT; ++i)
        if (hovA[i].v != hovA[i].t || pressA[i].v != pressA[i].t || visA[i].v != visA[i].t) return true;
    for (int i = 0; i < TG_COUNT; ++i)
        if (tgA[i].v != tgA[i].t) return true;
    return false;
}

// =====================================================================
//  ОТРИСОВКА
// =====================================================================
static void registerBtn(int id, const R& r) { btnR[id] = r; }

static void drawBtn(G::Graphics& g, const Theme& T, int id, const std::wstring& label, int style, float alpha) {
    R r = btnR[id];
    if (r.w <= 0 || alpha <= 0.01f) return;
    float h = hovA[id].v, p = pressA[id].v, inset = p * 1.5f * S;
    float x = r.x + inset, y = r.y - h * S + inset, w = r.w - 2 * inset, hh = r.h - 2 * inset;
    u32 txt = T.text;
    if (style == 0) {
        fillRRGrad(g, x, y, w, hh, 11 * S, mixc(T.accent, T.bg, h * 0.18f), T.accent, alpha);
        txt = T.bg;
    } else if (style == 2) {
        fillRR(g, x, y, w, hh, 11 * S, col(mixc(T.bad, T.bg, h * 0.18f), alpha));
        txt = T.bg;
    } else {
        fillRR(g, x, y, w, hh, 11 * S, col(mixc(T.card2, T.dim, h * 0.15f), alpha));
        strokeRR(g, x + 0.5f, y + 0.5f, w - 1.0f, hh - 1.0f, 11 * S, col(mixc(T.line, T.accent, h * 0.6f), alpha), 1.0f);
    }
    text(g, label, x, y, w, hh, 13.5f * S, true, txt, 1, true, false, alpha);
}

static void drawSwitch(G::Graphics& g, const Theme& T, int i, const R& r, float alpha) {
    tgR[i] = r;
    float t = tgA[i].v;
    u32 track = mixc(mixc(T.line, 0xFF888888, 0.3f), T.accent, t);
    fillRR(g, r.x, r.y, r.w, r.h, r.h / 2, col(track, alpha));
    float kr = r.h / 2 - 3 * S;
    fillCircle(g, r.x + r.h / 2 + t * (r.w - r.h), r.y + r.h / 2, kr, col(T.bg, alpha));
}

static void drawCheck(G::Graphics& g, float cx, float cy, float s, float p, u32 c, float alpha) {
    G::PointF pt[3] = {G::PointF(cx - 22 * s, cy + 2 * s), G::PointF(cx - 7 * s, cy + 16 * s), G::PointF(cx + 24 * s, cy - 16 * s)};
    float l1 = std::sqrt(15.0f * 15.0f + 14.0f * 14.0f), l2 = std::sqrt(31.0f * 31.0f + 32.0f * 32.0f), tot = l1 + l2;
    float d = clamp01(p) * tot;
    G::Pen pen(col(c, alpha), 6.0f * s);
    pen.SetStartCap(G::LineCapRound);
    pen.SetEndCap(G::LineCapRound);
    pen.SetLineJoin(G::LineJoinRound);
    if (d <= 0.01f) return;
    if (d <= l1) {
        float f = d / l1;
        g.DrawLine(&pen, pt[0].X, pt[0].Y, pt[0].X + (pt[1].X - pt[0].X) * f, pt[0].Y + (pt[1].Y - pt[0].Y) * f);
    } else {
        float f = (d - l1) / l2;
        g.DrawLine(&pen, pt[0].X, pt[0].Y, pt[1].X, pt[1].Y);
        g.DrawLine(&pen, pt[1].X, pt[1].Y, pt[1].X + (pt[2].X - pt[1].X) * f, pt[1].Y + (pt[2].Y - pt[1].Y) * f);
    }
}

static void setupG(G::Graphics& g) {
    g.SetSmoothingMode(G::SmoothingModeNone);
    g.SetTextRenderingHint(G::TextRenderingHintAntiAliasGridFit);
    g.SetPixelOffsetMode(G::PixelOffsetModeHalf);
}

static u32 sideA(const Theme&) { return 0xFF0A0A0A; }
static u32 sideB(const Theme&) { return 0xFF0A0A0A; }

// Неподвижная часть окна: фон, свечение, боковая панель с надписями. Строится один раз.
static void ensureStatic(HDC ref, int W, int H) {
    if (bgLayer.dc && layerW == W && layerH == H && layerS == S) return;
    layerW = W;
    layerH = H;
    layerS = S;
    bgLayer.ensure(ref, W, H);
    const Theme& T = dark ? DARK : LIGHT;
    {
        G::Graphics g(bgLayer.dc);
        setupG(g);
        g.Clear(col(T.bg));
        glow(g, (float)W * 0.92f, -30 * S, 330 * S, T.accent, dark ? 0.16f : 0.10f);
        G::LinearGradientBrush br(G::PointF(0.0f, 0.0f), G::PointF(SIDE_W * S, (float)H), col(sideA(T)), col(sideB(T)));
        g.FillRectangle(&br, 0.0f, 0.0f, SIDE_W * S, (float)H);
        text(g, APP_NAME, 28 * S, 108 * S, 190 * S, 34 * S, 26 * S, true, 0xFFFFFFFF, 0);
        text(g, uninstallMode ? L"Удаление программы" : L"Установка программы", 28 * S, 142 * S, 190 * S, 20 * S, 12.5f * S, false, 0xFFFFFFFF, 0);
        text(g, std::wstring(L"Версия ") + APP_VER, 28 * S, (float)H - 50 * S, 190 * S, 18 * S, 11.5f * S, false, 0xFFFFFFFF, 0);
    }
    GdiFlush();
    glowA.makeGlow(ref, (int)(190 * S), 0xFFFFFFFF, 0.0f);
    glowB.makeGlow(ref, (int)(210 * S), T.accent2, 0.0f);
}

// подвижная часть боковой панели: логотип и список шагов
static void drawSidebarDyn(G::Graphics& g, const Theme& T, int H) {
    float t = nowSec();
    u32 a = sideA(T);
    float k = clamp01(t / 0.7f);
    float sc = 0.25f + 0.75f * easeBack(k);
    float ls = 62 * S * sc, lx = 28 * S + (62 * S - ls) / 2, ly = 34 * S + (62 * S - ls) / 2;
    logoMark(g, lx, ly, ls, 0xFFFFFFFF, 0xFFFFFFFF, k);
    const wchar_t* steps[5] = {L"Приветствие", L"Инструкция", L"Параметры", L"Установка", L"Готово"};
    const wchar_t* usteps[2] = {L"Подтверждение", L"Готово"};
    int n = uninstallMode ? 2 : 5;
    int cur = 0;
    switch (page) {
        case P_WELCOME: cur = 0; break;
        case P_GUIDE: cur = 1; break;
        case P_OPTIONS: cur = 2; break;
        case P_INSTALL:
        case P_ERROR: cur = 3; break;
        case P_DONE: cur = 4; break;
        case P_UCONFIRM:
        case P_UWORK: cur = 0; break;
        case P_UDONE: cur = 1; break;
    }
    float y0 = 210 * S, dy = 40 * S;
    for (int i = 0; i < n; ++i) {
        float y = y0 + (float)i * dy;
        bool done = i < cur, now = i == cur;
        if (i + 1 < n) line(g, 40 * S, y + 11 * S, 40 * S, y + dy - 11 * S, col(0xFFFFFFFF, i < cur ? 0.85f : 0.25f), 2.0f * S);
        float pulse = now ? 0.5f + 0.5f * std::sin(t * 3.0f) : 0.0f;
        if (now) fillCircle(g, 40 * S, y, (11 + 4 * pulse) * S, col(0xFFFFFFFF, 0.18f));
        fillCircle(g, 40 * S, y, 8 * S, col(done || now ? 0xFFFFFFFF : 0xFF555555));
        if (done) {
            G::Pen p(col(a), 1.8f * S);
            p.SetStartCap(G::LineCapRound);
            p.SetEndCap(G::LineCapRound);
            G::PointF c[3] = {G::PointF(36.5f * S, y), G::PointF(39 * S, y + 2.8f * S), G::PointF(43.5f * S, y - 2.8f * S)};
            g.DrawLines(&p, c, 3);
        }
        text(g, uninstallMode ? usteps[i] : steps[i], 62 * S, y - 12 * S, 160 * S, 24 * S, 13.5f * S, now, 0xFFFFFFFF, 0, true, false,
             now ? 1.0f : (done ? 0.85f : 0.55f));
    }
    (void)H;
}

static void card(G::Graphics& g, const Theme& T, float x, float y, float w, float h, float rad, float alpha) {
    fillRR(g, x, y, w, h, rad, col(T.card, alpha));
    strokeRR(g, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, rad, col(T.line, alpha), 1.0f);
}

// содержимое страницы. a — прозрачность, age — секунд с момента показа
static void drawPage(G::Graphics& g, const Theme& T, Page p, float a, float age, int W, int H) {
    float x0 = SIDE_W * S + 40 * S, cw = (float)W - x0 - 40 * S;
    float ty = 44 * S;
    auto reveal = [&](float delay) { return easeOut(clamp01((age - delay) / 0.5f)); };

    if (p == P_WELCOME) {
        text(g, L"Добро пожаловать!", x0, ty, cw, 40 * S, 30 * S, true, T.text, 0, true, false, a);
        text(g, L"SysMon — мониторинг, диагностика и администрирование Windows в одном окне.", x0, ty + 48 * S, cw, 46 * S, 14.5f * S, false, T.dim, 0,
             false, true, a);
        const wchar_t* t1[4] = {L"Живые показатели", L"Оценка состояния", L"Безопасное управление", L"Современный вид"};
        const wchar_t* t2[4] = {L"Процессор, память и диск в реальном времени, график за 90 секунд", L"Число от 0 до 100 и понятные советы, что сделать",
                                L"Завершение процессов и очистка temp только по подтверждению", L"Светлая и тёмная темы, маскот Пиксель"};
        u32 cc[4] = {T.accent, T.good, T.warn, T.accent2};
        for (int i = 0; i < 4; ++i) {
            float rv = reveal(0.25f + 0.12f * (float)i);
            float y = ty + 120 * S + (float)i * 62 * S + (1.0f - rv) * 16 * S;
            card(g, T, x0, y, cw, 52 * S, 13 * S, a * rv);
            fillRR(g, x0 + 12 * S, y + 12 * S, 28 * S, 28 * S, 9 * S, col(cc[i], 0.20f * a * rv));
            fillCircle(g, x0 + 26 * S, y + 26 * S, 5 * S, col(cc[i], a * rv));
            text(g, t1[i], x0 + 54 * S, y + 6 * S, cw - 66 * S, 22 * S, 14 * S, true, T.text, 0, true, false, a * rv);
            text(g, t2[i], x0 + 54 * S, y + 27 * S, cw - 66 * S, 20 * S, 12 * S, false, T.dim, 0, true, false, a * rv);
        }
        float rv = reveal(0.8f);
        text(g, fmt(L"Windows 7 / 10 / 11  ·  около %lu МБ на диске  ·  права администратора не нужны", (sizeKB + 1023) / 1024 + 1), x0,
             ty + 120 * S + 4 * 62 * S + 8 * S, cw, 22 * S, 12 * S, false, T.dim, 0, true, false, a * rv);
    } else if (p == P_GUIDE) {
        text(g, L"Как установить", x0, ty, cw, 40 * S, 28 * S, true, T.text, 0, true, false, a);
        text(g, L"Всего четыре шага, это займёт меньше минуты.", x0, ty + 46 * S, cw, 24 * S, 14 * S, false, T.dim, 0, true, false, a);
        const wchar_t* h1[4] = {L"Выберите параметры", L"Нажмите «Установить»", L"Подождите несколько секунд", L"Запустите SysMon"};
        const wchar_t* h2[4] = {L"Папка установки, ярлыки на рабочем столе и в меню «Пуск».",
                                L"Права администратора не нужны: программа ставится только для вашей учётной записи.",
                                L"Установщик скопирует файлы, создаст ярлыки и запись для удаления.",
                                L"Ярлык появится в «Пуске». Удалить программу можно в «Параметры → Приложения»."};
        for (int i = 0; i < 4; ++i) {
            float rv = reveal(0.15f + 0.16f * (float)i);
            float y = ty + 92 * S + (float)i * 70 * S + (1.0f - rv) * 18 * S;
            fillCircle(g, x0 + 18 * S, y + 20 * S, 17 * S, col(T.accent, 0.18f * a * rv));
            text(g, fmt(L"%d", i + 1), x0, y + 2 * S, 36 * S, 36 * S, 16 * S, true, T.accent, 1, true, false, a * rv);
            if (i < 3) line(g, x0 + 18 * S, y + 40 * S, x0 + 18 * S, y + 70 * S, col(T.line, a * rv), 2.0f * S);
            text(g, h1[i], x0 + 48 * S, y, cw - 50 * S, 22 * S, 15 * S, true, T.text, 0, true, false, a * rv);
            text(g, h2[i], x0 + 48 * S, y + 22 * S, cw - 50 * S, 36 * S, 12.5f * S, false, T.dim, 0, false, true, a * rv);
        }
        text(g, L"SysMon не использует интернет и ничего не отправляет.", x0, (float)H - 112 * S, cw, 22 * S, 12.5f * S, true, T.good, 0, true, false, a * reveal(0.8f));
    } else if (p == P_OPTIONS) {
        text(g, L"Параметры установки", x0, ty, cw, 40 * S, 28 * S, true, T.text, 0, true, false, a);
        text(g, L"Папка установки", x0, ty + 56 * S, cw, 20 * S, 12.5f * S, true, T.dim, 0, true, false, a);
        float by = ty + 80 * S;
        card(g, T, x0, by, cw - 122 * S, 42 * S, 11 * S, a);
        text(g, installDir, x0 + 14 * S, by, cw - 122 * S - 28 * S, 42 * S, 12.5f * S, false, T.text, 0, true, false, a);
        registerBtn(BN_BROWSE, R(x0 + cw - 110 * S, by, 110 * S, 42 * S));
        drawBtn(g, T, BN_BROWSE, L"Изменить…", 1, a);
        const wchar_t* lab[3] = {L"Ярлык на рабочем столе", L"Ярлык в меню «Пуск»", L"Запустить SysMon после установки"};
        int idx[3] = {TG_DESK, TG_START, TG_LAUNCH};
        for (int i = 0; i < 3; ++i) {
            float rv = reveal(0.1f + 0.1f * (float)i);
            float y = by + 64 * S + (float)i * 50 * S;
            card(g, T, x0, y, cw, 42 * S, 12 * S, a * rv);
            text(g, lab[i], x0 + 16 * S, y, cw - 90 * S, 42 * S, 14 * S, false, T.text, 0, true, false, a * rv);
            drawSwitch(g, T, idx[i], R(x0 + cw - 62 * S, y + 8 * S, 46 * S, 26 * S), a * rv);
        }
        float sy = by + 64 * S + 3 * 50 * S + 2 * S;
        text(g, fmt(L"Потребуется около %lu МБ. Права администратора не нужны.", (sizeKB + 1023) / 1024 + 1), x0, sy, cw, 22 * S, 12 * S, false, T.dim, 0, true,
             false, a);
        // что именно будет установлено
        float rv = reveal(0.5f), cy2 = sy + 34 * S;
        card(g, T, x0, cy2, cw, 62 * S, 12 * S, a * rv);
        fillRR(g, x0 + 12 * S, cy2 + 14 * S, 4 * S, 34 * S, 2 * S, col(T.accent, a * rv));
        text(g, L"Что будет установлено", x0 + 28 * S, cy2 + 6 * S, cw - 40 * S, 22 * S, 13 * S, true, T.text, 0, true, false, a * rv);
        text(g, L"Программа SysMon, инструкция, программа удаления и запись в «Параметры → Приложения».", x0 + 28 * S, cy2 + 28 * S, cw - 40 * S, 32 * S, 12 * S,
             false, T.dim, 0, false, true, a * rv);
    } else if (p == P_INSTALL || p == P_UWORK) {
        bool un = p == P_UWORK;
        text(g, un ? L"Удаление…" : L"Установка…", x0, ty, cw, 40 * S, 28 * S, true, T.text, 0, true, false, a);
        text(g, L"Пожалуйста, не закрывайте окно.", x0, ty + 46 * S, cw, 24 * S, 14 * S, false, T.dim, 0, true, false, a);
        // слева — кольцо прогресса, справа — список шагов
        float r = 70 * S, cx = x0 + r + 16 * S, cy = ty + 96 * S + r + 22 * S;
        float f = clamp01(shownProg);
        u32 c1 = un ? T.bad : T.accent, c2 = un ? T.warn : T.accent2;
        ring(g, cx, cy, r, 13 * S, f, mixc(T.line, T.card, 0.2f), c1, c2, a);
        float ang = age * 200.0f;  // бегущий блик по кольцу
        if (f > 0.03f && f < 0.995f) {
            G::Pen sh(col(T.bg, 0.0f), 13 * S);
            sh.SetStartCap(G::LineCapRound);
            sh.SetEndCap(G::LineCapRound);
            g.DrawArc(&sh, cx - r, cy - r, 2 * r, 2 * r, 135.0f + std::fmod(ang, 270.0f * f), 6.0f);
        }
        text(g, fmt(L"%d%%", f > 0.992f ? 100 : (int)(f * 100.0f)), cx - r, cy - 24 * S, 2 * r, 48 * S, 34 * S, true, T.text, 1, true, false, a);
        const Step* steps = un ? UNINSTALL_STEPS : INSTALL_STEPS;
        int n = un ? UNINSTALL_N : INSTALL_N;
        LONG done = job.done, curStep = job.cur;
        float lx = cx + r + 40 * S, lw = x0 + cw - lx, rowH = 40 * S, y = cy - (float)n * rowH / 2;
        for (int i = 0; i < n; ++i, y += rowH) {
            bool isDone = i < done || job.state == 2, isCur = !isDone && i == curStep;
            float my = y + rowH / 2;
            if (i + 1 < n) line(g, lx + 11 * S, my + 12 * S, lx + 11 * S, my + rowH - 12 * S, col(isDone ? c1 : T.line, a * (isDone ? 0.6f : 1.0f)), 2.0f * S);
            if (isDone) {
                fillCircle(g, lx + 11 * S, my, 10 * S, col(T.good, a));
                G::Pen pen(col(T.bg, a), 2.0f * S);
                pen.SetStartCap(G::LineCapRound);
                pen.SetEndCap(G::LineCapRound);
                pen.SetLineJoin(G::LineJoinRound);
                G::PointF ck[3] = {G::PointF(lx + 6.5f * S, my), G::PointF(lx + 10 * S, my + 3.6f * S), G::PointF(lx + 16 * S, my - 4.2f * S)};
                g.DrawLines(&pen, ck, 3);
            } else if (isCur) {
                float pulse = 0.5f + 0.5f * std::sin(age * 5.0f);
                fillCircle(g, lx + 11 * S, my, (10 + 3 * pulse) * S, col(c1, 0.20f * a));
                fillCircle(g, lx + 11 * S, my, 6 * S, col(c1, a));
            } else {
                strokeRR(g, lx + 3 * S, my - 8 * S, 16 * S, 16 * S, 8 * S, col(T.dim, 0.5f * a), 1.5f * S);
            }
            u32 tc = isDone ? T.dim : (isCur ? T.text : T.dim);
            text(g, steps[i].label, lx + 34 * S, y, lw - 34 * S, rowH, 13.5f * S, isCur, tc, 0, true, false, a * (isDone || isCur ? 1.0f : 0.7f));
        }
    } else if (p == P_DONE || p == P_UDONE) {
        bool un = p == P_UDONE;
        float cx = x0 + cw / 2, cy = ty + 120 * S;
        float pr = clamp01((age - 0.1f) / 0.6f);
        float pulse = clamp01((age - 0.1f) / 1.2f);
        fillCircle(g, cx, cy, (50 + 40 * pulse) * S, col(T.good, 0.10f * a * (1.0f - pulse)));
        fillCircle(g, cx, cy, 52 * S * easeOut(pr), col(T.good, 0.16f * a));
        drawCheck(g, cx, cy, S * 1.2f, easeInOut(clamp01((age - 0.45f) / 0.55f)), T.good, a);
        text(g, un ? L"SysMon удалён" : L"Установка завершена", x0, cy + 74 * S, cw, 40 * S, 28 * S, true, T.text, 1, true, false, a);
        text(g, un ? L"Спасибо, что пользовались программой." : L"SysMon готов к работе. Ярлык находится в меню «Пуск».", x0, cy + 118 * S, cw, 26 * S,
             14 * S, false, T.dim, 0 == 1 ? 0 : 1, true, false, a);
        if (!un) {
            float y = cy + 160 * S;
            card(g, T, x0 + 20 * S, y, cw - 40 * S, 44 * S, 12 * S, a);
            text(g, L"Запустить SysMon", x0 + 36 * S, y, cw - 120 * S, 44 * S, 14 * S, false, T.text, 0, true, false, a);
            drawSwitch(g, T, TG_LAUNCH, R(x0 + cw - 82 * S, y + 9 * S, 46 * S, 26 * S), a);
        }
        float rv = reveal(0.9f), iy = cy + 222 * S;
        card(g, T, x0 + 20 * S, iy, cw - 40 * S, 54 * S, 12 * S, a * rv);
        fillRR(g, x0 + 32 * S, iy + 12 * S, 4 * S, 30 * S, 2 * S, col(T.accent, a * rv));
        text(g, un ? L"Отчёты из папки «Документы\\SysMon» не тронуты. Установить SysMon снова можно запустив установщик." :
                     L"Запуск: «Пуск» → SysMon. Удаление: «Параметры» → «Приложения» → SysMon.",
             x0 + 48 * S, iy, cw - 88 * S, 54 * S, 12 * S, false, T.dim, 0, true, true, a * rv);
    } else if (p == P_ERROR) {
        text(g, L"Что-то пошло не так", x0, ty, cw, 40 * S, 28 * S, true, T.bad, 0, true, false, a);
        text(g, errorText, x0, ty + 56 * S, cw, 90 * S, 14 * S, false, T.text, 0, false, true, a);
        float y = ty + 168 * S;
        card(g, T, x0, y, cw, 118 * S, 12 * S, a);
        text(g, L"Что можно сделать", x0 + 18 * S, y + 8 * S, cw - 36 * S, 24 * S, 13.5f * S, true, T.text, 0, true, false, a);
        text(g, L"•  Закройте SysMon, если он запущен, и повторите установку.\n•  Выберите другую папку — кнопка «Изменить…» на шаге «Параметры».\n•  Если папка защищена, запустите установщик от имени администратора.",
             x0 + 18 * S, y + 36 * S, cw - 36 * S, 78 * S, 12.5f * S, false, T.dim, 0, false, true, a);
        text(g, L"Нажмите «Назад», чтобы изменить параметры и повторить попытку.", x0, y + 128 * S, cw, 40 * S, 12.5f * S, false, T.dim, 0, false, true, a);
    } else if (p == P_UCONFIRM) {
        text(g, L"Удаление SysMon", x0, ty, cw, 40 * S, 28 * S, true, T.text, 0, true, false, a);
        text(g, L"Программа будет удалена с этого компьютера:\n" + installDir, x0, ty + 52 * S, cw, 70 * S, 14 * S, false, T.dim, 0, false, true, a);
        float y = ty + 136 * S;
        card(g, T, x0, y, cw, 44 * S, 12 * S, a);
        text(g, L"Удалить также настройки (тема)", x0 + 16 * S, y, cw - 90 * S, 44 * S, 14 * S, false, T.text, 0, true, false, a);
        drawSwitch(g, T, TG_SETTINGS, R(x0 + cw - 62 * S, y + 9 * S, 46 * S, 26 * S), a);
        text(g, L"Отчёты в папке «Документы\\SysMon» останутся нетронутыми.", x0, y + 54 * S, cw, 22 * S, 12 * S, false, T.dim, 0, true, false, a);
        float rv = reveal(0.4f), iy = y + 92 * S;
        card(g, T, x0, iy, cw, 110 * S, 12 * S, a * rv);
        text(g, L"Будет удалено", x0 + 18 * S, iy + 8 * S, cw - 36 * S, 24 * S, 13.5f * S, true, T.text, 0, true, false, a * rv);
        text(g, L"•  программа SysMon и инструкция\n•  ярлыки на рабочем столе и в меню «Пуск»\n•  запись в «Параметры» → «Приложения»", x0 + 18 * S, iy + 36 * S,
             cw - 36 * S, 70 * S, 12.5f * S, false, T.dim, 0, false, true, a * rv);
    }
}

static void paintFrame(HDC hdc, int W, int H) {
    const Theme& T = dark ? DARK : LIGHT;
    ensureStatic(hdc, W, H);
    back.ensure(hdc, W, H);
    BitBlt(back.dc, 0, 0, W, H, bgLayer.dc, 0, 0, SRCCOPY);
    {  // плавающие световые пятна в боковой панели — готовые спрайты, почти бесплатно
        float t = nowSec();
        int sv = SaveDC(back.dc);
        IntersectClipRect(back.dc, 0, 0, (int)(SIDE_W * S), H);
        glowA.draw(back.dc, (int)(SIDE_W * S * (0.5f + 0.35f * std::sin(t * 0.6f))), (int)((float)H * (0.25f + 0.1f * std::cos(t * 0.5f))));
        glowB.draw(back.dc, (int)(SIDE_W * S * (0.5f + 0.4f * std::cos(t * 0.45f))), (int)((float)H * (0.85f + 0.06f * std::sin(t * 0.7f))));
        RestoreDC(back.dc, sv);
    }
    GdiFlush();
    {
        G::Graphics g(back.dc);
        setupG(g);
        for (int i = 0; i < BN_COUNT; ++i) btnR[i] = R();
        for (int i = 0; i < TG_COUNT; ++i) tgR[i] = R();
        drawSidebarDyn(g, T, H);
        g.SetClip(G::RectF(SIDE_W * S, 0.0f, (float)W - SIDE_W * S, (float)H));
        float bw = 150 * S, bh = 44 * S;
        float by = (float)H - 70 * S, bx = (float)W - 40 * S - bw;
        R rNext(bx, by, bw, bh), rBack(bx - 12 * S - 120 * S, by, 120 * S, bh);
        float age = nowSec() - pageStart;
        if (inTrans()) {
            float p = transP();
            float oa = 1.0f - smooth01(p / 0.4f);  // старая страница гаснет и уезжает влево
            if (oa > 0.01f) {
                g.TranslateTransform(-26 * S * easeOut(p), 0.0f);
                drawPage(g, T, prevPage, oa, 9.0f, W, H);
                g.ResetTransform();
            }
            float ne = smooth01((p - 0.2f) / 0.8f);  // новая появляется чуть позже и выезжает справа
            g.TranslateTransform((1.0f - ne) * 28 * S, 0.0f);
            drawPage(g, T, page, ne, age, W, H);
            g.ResetTransform();
        } else {
            drawPage(g, T, page, 1.0f, age, W, H);
        }
        // кнопки навигации плавно появляются и гаснут независимо от страниц
        if (visA[BN_NEXT].v > 0.01f) {
            if (visA[BN_NEXT].v > 0.5f) registerBtn(BN_NEXT, rNext);
            else btnR[BN_NEXT] = R();
            R keep = btnR[BN_NEXT];
            if (keep.w <= 0) btnR[BN_NEXT] = rNext;
            drawBtn(g, T, BN_NEXT, nextLabel(), page == P_UCONFIRM ? 2 : 0, visA[BN_NEXT].v);
            if (visA[BN_NEXT].v <= 0.5f) btnR[BN_NEXT] = R();
        }
        if (visA[BN_BACK].v > 0.01f) {
            btnR[BN_BACK] = rBack;
            drawBtn(g, T, BN_BACK, backLabel(), 1, visA[BN_BACK].v);
            if (visA[BN_BACK].v <= 0.5f) btnR[BN_BACK] = R();
        }
        if (page == P_OPTIONS && !inTrans() && btnR[BN_BROWSE].w <= 0) btnR[BN_BROWSE] = R();
    }
    GdiFlush();
}

// =====================================================================
//  ОКНО
// =====================================================================
static void updateHover(float mx, float my) {
    int hb = -1, ht = -1;
    for (int i = 0; i < BN_COUNT; ++i)
        if (btnR[i].in(mx, my)) hb = i;
    for (int i = 0; i < TG_COUNT; ++i)
        if (tgR[i].in(mx, my)) ht = i;
    hoverBtn = hb;
    hoverTg = ht;
    for (int i = 0; i < BN_COUNT; ++i) hovA[i].set(i == hb ? 1.0f : 0.0f);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            hMain = hwnd;
            S = FONT_SCALE = fitScale(dpiScale(hwnd));
            dark = systemDark();
            for (int i = 0; i < BN_COUNT; ++i) {
                hovA[i].speed = 16.0f;
                pressA[i].speed = 30.0f;
                visA[i].speed = 14.0f;
                visA[i].snap(0.0f);
            }
            for (int i = 0; i < TG_COUNT; ++i) {
                tgA[i].speed = 14.0f;
                tgA[i].snap(tgOn[i] ? 1.0f : 0.0f);
            }
            const Theme& t = dark ? DARK : LIGHT;
            dwmTheme(hwnd, dark, t.bg, t.text);
            transStart = -10.0f;
            pageStart = 0.0f;
            // готовим фон заранее, чтобы первый кадр не «подвисал»
            RECT rc;
            GetClientRect(hwnd, &rc);
            HDC dc = GetDC(hwnd);
            ensureStatic(dc, rc.right - rc.left, rc.bottom - rc.top);
            ReleaseDC(hwnd, dc);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            int W = rc.right - rc.left, H = rc.bottom - rc.top;
            if (W > 0 && H > 0) {
                paintFrame(hdc, W, H);
                BitBlt(hdc, 0, 0, W, H, back.dc, 0, 0, SRCCOPY);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_DPICHANGED: {
            S = fitScale((float)HIWORD(wp) / 96.0f);
            RECT* sug = (RECT*)lp;
            SetWindowPos(hwnd, nullptr, sug->left, sug->top, sug->right - sug->left, sug->bottom - sug->top, SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_MOUSEMOVE:
            if (!tracked) {
                TRACKMOUSEEVENT tme;
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                tme.dwHoverTime = 0;
                TrackMouseEvent(&tme);
                tracked = true;
            }
            updateHover((float)GET_X_LPARAM(lp), (float)GET_Y_LPARAM(lp));
            return 0;
        case WM_MOUSELEAVE:
            tracked = false;
            hoverBtn = hoverTg = -1;
            for (int i = 0; i < BN_COUNT; ++i) hovA[i].set(0.0f);
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                SetCursor(LoadCursorW(nullptr, (hoverBtn >= 0 || hoverTg >= 0) ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        case WM_LBUTTONDOWN: {
            float mx = (float)GET_X_LPARAM(lp), my = (float)GET_Y_LPARAM(lp);
            for (int i = 0; i < BN_COUNT; ++i)
                if (btnR[i].in(mx, my)) {
                    pressBtn = i;
                    pressA[i].set(1.0f);
                    SetCapture(hwnd);
                    break;
                }
            if (pressBtn < 0 && !inTrans()) {
                for (int i = 0; i < TG_COUNT; ++i)
                    if (tgR[i].in(mx, my)) {
                        tgOn[i] = !tgOn[i];
                        tgA[i].set(tgOn[i] ? 1.0f : 0.0f);
                    }
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            if (pressBtn >= 0) {
                int id = pressBtn;
                pressBtn = -1;
                ReleaseCapture();
                pressA[id].set(0.0f);
                float mx = (float)GET_X_LPARAM(lp), my = (float)GET_Y_LPARAM(lp);
                if (btnR[id].in(mx, my) && !inTrans()) {
                    if (id == BN_NEXT) next();
                    else if (id == BN_BACK) back_();
                    else if (id == BN_BROWSE) browse();
                }
            }
            return 0;
        }
        case WM_KEYDOWN:
            if (inTrans()) return 0;
            if (wp == VK_RETURN && btnR[BN_NEXT].w > 0 && page != P_UCONFIRM) next();
            else if (wp == VK_ESCAPE && page != P_INSTALL && page != P_UWORK) DestroyWindow(hwnd);
            return 0;
        case WM_CLOSE:
            if (page == P_INSTALL || page == P_UWORK) return 0;  // во время работы не закрываем
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            if (uninstallMode && (page == P_UDONE)) scheduleSelfDelete();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nShow) {
    dpiAware();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    G::GdiplusStartupInput gsi;
    ULONG_PTR token = 0;
    G::GdiplusStartup(&token, &gsi, nullptr);

    LARGE_INTEGER fq;
    QueryPerformanceFrequency(&fq);
    qpcFreq = (double)fq.QuadPart;
    qpcStart = qpcNow();

    // таймер Windows с точностью 1 мс: кадры идут ровно, без «дерганья» из-за шага в 15,6 мс
    typedef UINT(WINAPI * TimePeriod)(UINT);
    HMODULE winmm = LoadLibraryW(L"winmm.dll");
    TimePeriod beginP = winmm ? reinterpret_cast<TimePeriod>(GetProcAddress(winmm, "timeBeginPeriod")) : nullptr;
    TimePeriod endP = winmm ? reinterpret_cast<TimePeriod>(GetProcAddress(winmm, "timeEndPeriod")) : nullptr;
    if (beginP) beginP(1);

    wchar_t me[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, me, MAX_PATH);
    selfPath = me;
    uninstallMode = wcsstr(GetCommandLineW(), L"/uninstall") != nullptr;
    if (uninstallMode) {
        size_t sl = selfPath.find_last_of(L'\\');
        installDir = sl == std::wstring::npos ? L"" : selfPath.substr(0, sl);
        page = prevPage = P_UCONFIRM;
    } else {
        installDir = knownFolder(CSIDL_LOCAL_APPDATA) + L"\\Programs\\SysMon";
        page = prevPage = P_WELCOME;
        sizeKB = resSizeKB(IDR_EXE) + resSizeKB(IDR_GUIDE) + 64;
    }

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
    wc.lpszClassName = L"SysMonSetupWnd";
    RegisterClassExW(&wc);

    float s0 = fitScale(dpiScale(nullptr));
    RECT rc = {0, 0, (int)(800 * s0), (int)(540 * s0)};
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;  // окно фиксированного размера
    AdjustWindowRect(&rc, style, FALSE);
    int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int px = wa.left + ((wa.right - wa.left) - ww) / 2, py = wa.top + ((wa.bottom - wa.top) - wh) / 2;
    if (px < wa.left) px = wa.left;
    if (py < wa.top) py = wa.top;
    HWND hwnd = CreateWindowExW(0, L"SysMonSetupWnd", uninstallMode ? L"Удаление SysMon" : L"Установка SysMon", style, px, py, ww, wh, nullptr, nullptr,
                                hInst, nullptr);
    if (!hwnd) return 1;
    // первый кадр рисуем до показа окна — оно сразу появляется готовым, без белой вспышки
    pageStart = nowSec() + 0.05f;
    ShowWindow(hwnd, nShow);
    UpdateWindow(hwnd);

    // Собственный цикл кадров: сообщения обрабатываются сразу, кадры строятся по ровной сетке времени.
    MSG m;
    bool quit = false;
    double nextFrame = qpcNow(), lastFrame = nextFrame;
    while (!quit) {
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT) {
                quit = true;
                break;
            }
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        if (quit) break;
        if (IsIconic(hwnd)) {  // свёрнуто — не рисуем, ждём сообщений
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 200, QS_ALLINPUT);
            nextFrame = lastFrame = qpcNow();
            continue;
        }
        double now = qpcNow();
        if (now >= nextFrame) {
            float dt = (float)(now - lastFrame);
            if (dt > 0.05f) dt = 0.05f;
            lastFrame = now;
            tickFrame(dt);
            InvalidateRect(hwnd, nullptr, FALSE);
            UpdateWindow(hwnd);  // рисуем сразу, не дожидаясь очереди сообщений
            double step = busyNow() ? 1.0 / 60.0 : 1.0 / 30.0;
            nextFrame += step;
            double after = qpcNow();
            if (nextFrame < after) nextFrame = after;  // отстали — не пытаемся «догонять» пачкой кадров
        }
        double wait = (nextFrame - qpcNow()) * 1000.0;
        if (wait >= 1.0) MsgWaitForMultipleObjects(0, nullptr, FALSE, (DWORD)wait, QS_ALLINPUT);
    }
    back.release();
    bgLayer.release();
    glowA.release();
    glowB.release();
    fonts().freeAll();
    G::GdiplusShutdown(token);
    CoUninitialize();
    if (endP) endP(1);
    return (int)m.wParam;
}
