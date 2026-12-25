#pragma once
// Игровой оверлей (бета): FPS, время кадра, нагрузка, температуры, частоты и мощность с графиками поверх игры.
// Опрос идёт в отдельном потоке с пониженным приоритетом и только пока оверлей включён.
// Температуры процессора и диска берутся из LibreHardwareMonitor (127.0.0.1), своих драйверов программа не ставит.
// В игру ничего не внедряется: это обычное прозрачное для мыши окно «поверх всех».
// Виден в оконном и «безрамочном» режимах; поверх эксклюзивного полного экрана Windows его не покажет.
#include <evntrace.h>
#include <evntcons.h>
#include <pdh.h>
#include <vector>
#include <winhttp.h>

namespace ovl {

enum { M_FPS, M_LOW, M_FT, M_CPU, M_CTEMP, M_CCLK, M_CPWR, M_GPU, M_TEMP, M_GCLK, M_GPWR, M_VRAM, M_GFAN, M_RAM, M_SSD, M_FAN, M_COUNT };
static const wchar_t* NAME[M_COUNT] = {L"FPS", L"FPS 1% low", L"Кадр, мс", L"Процессор", L"Темп. CPU", L"Частота CPU", L"Мощн. CPU", L"Видеокарта",
                                      L"Темп. GPU", L"Частота GPU", L"Мощн. GPU", L"Видеопамять", L"Кулер GPU", L"ОЗУ", L"Темп. диска", L"Кулеры"};
static const wchar_t* KEY[M_COUNT] = {L"fps", L"low", L"frametime", L"cpu", L"cputemp", L"cpuclock", L"cpupower", L"gpu",
                                     L"temp", L"gpuclock", L"gpupower", L"vram", L"gpufan", L"ram", L"ssdtemp", L"fan"};
static const wchar_t* UNIT[M_COUNT] = {L"", L"", L"", L"%", L" °C", L" МГц", L" Вт", L"%", L" °C", L" МГц", L" Вт", L" ГБ", L"%", L"%", L" °C", L" об/м"};
static bool show[M_COUNT] = {true, true, false, true, true, false, false, true, true, false, false, true, false, true, false, false};
static bool graphs = true;
static int corner = 1, size = 1, opacity = 85, period = 1000;  // угол 0..3, размер 0..2, непрозрачность в %, интервал в мс
static double val[M_COUNT];                                    // -1 — нет данных (копия для окна)
static std::vector<double> hist[M_COUNT];
static bool sensorsOk = false;
static HWND wnd = nullptr;
static std::wstring ini;

// ---------- FPS: системные события Present (ETW). Нужны права администратора ----------
static TRACEHANDLE session = 0, consumer = (TRACEHANDLE)-1;
static HANDLE thread = nullptr;
static volatile LONG frames = 0;
static float ft[1024];             // длительности последних кадров, мс
static volatile LONG ftCount = 0;  // сколько записано всего
static LONGLONG lastFrame = 0;
static volatile DWORD target = 0;
static ULONG fpsError = 0;
static const GUID DXGI = {0xCA11C036, 0x0102, 0x4A2D, {0xA6, 0xAD, 0xF0, 0x3C, 0xFE, 0xD5, 0xD3, 0xC9}};
static const GUID D3D9 = {0x783ACA0A, 0x790E, 0x4D7F, {0x84, 0x51, 0xAA, 0x85, 0x05, 0x11, 0xC6, 0xB9}};
static wchar_t SESSION[] = L"SysMonOverlayFps";
struct Props {
    EVENT_TRACE_PROPERTIES p;
    wchar_t name[64];
};
static void fillProps(Props& b) {
    ZeroMemory(&b, sizeof(b));
    b.p.Wnode.BufferSize = sizeof(b);
    b.p.Wnode.Flags = WNODE_FLAG_TRACED_GUID;
    b.p.Wnode.ClientContext = 1;
    b.p.LogFileMode = EVENT_TRACE_REAL_TIME_MODE;
    b.p.LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
}
static void WINAPI onEvent(PEVENT_RECORD e) {
    if (e->EventHeader.ProcessId != target) return;
    USHORT id = e->EventHeader.EventDescriptor.Id;
    if ((IsEqualGUID(e->EventHeader.ProviderId, DXGI) && id == 42) || (IsEqualGUID(e->EventHeader.ProviderId, D3D9) && id == 1))
    {
        InterlockedIncrement(&frames);
        LONGLONG now = e->EventHeader.TimeStamp.QuadPart;  // в единицах по 100 нс
        if (lastFrame && now > lastFrame && now - lastFrame < 10000000) ft[InterlockedIncrement(&ftCount) % 1024] = (now - lastFrame) / 10000.0f;
        lastFrame = now;
    }
}
// Просим Windows присылать только одно событие на кадр (Windows 8.1+): так сбор почти не нагружает систему
static void enable(const GUID& provider, USHORT eventId) {
    struct {
        BOOLEAN filterIn;
        UCHAR reserved;
        USHORT count;
        USHORT ids[1];
    } ids = {TRUE, 0, 1, {eventId}};
    EVENT_FILTER_DESCRIPTOR desc;
    desc.Ptr = (ULONGLONG)(ULONG_PTR)&ids;
    desc.Size = sizeof(ids);
    desc.Type = 0x80000200;  // EVENT_FILTER_TYPE_EVENT_ID
    ENABLE_TRACE_PARAMETERS p;
    ZeroMemory(&p, sizeof(p));
    p.Version = 2;
    p.EnableFilterDesc = &desc;
    p.FilterDescCount = 1;
    if (EnableTraceEx2(session, &provider, EVENT_CONTROL_CODE_ENABLE_PROVIDER, TRACE_LEVEL_INFORMATION, 0, 0, 0, &p) != ERROR_SUCCESS)
        EnableTraceEx2(session, &provider, EVENT_CONTROL_CODE_ENABLE_PROVIDER, TRACE_LEVEL_INFORMATION, 0, 0, 0, nullptr);
}
static DWORD WINAPI pump(LPVOID) {
    ProcessTrace(&consumer, 1, nullptr, nullptr);
    return 0;
}
static void fpsStop() {
    if (session) {
        Props b;
        fillProps(b);
        ControlTraceW(session, nullptr, &b.p, EVENT_TRACE_CONTROL_STOP);
        session = 0;
    }
    if (consumer != (TRACEHANDLE)-1) CloseTrace(consumer);
    if (thread) {
        WaitForSingleObject(thread, 2000);
        CloseHandle(thread);
        thread = nullptr;
    }
    consumer = (TRACEHANDLE)-1;
}
static void fpsStart() {
    Props b;
    fillProps(b);
    fpsError = StartTraceW(&session, SESSION, &b.p);
    if (fpsError == ERROR_ALREADY_EXISTS) {  // сессия осталась после аварийного закрытия
        fillProps(b);
        ControlTraceW(0, SESSION, &b.p, EVENT_TRACE_CONTROL_STOP);
        fillProps(b);
        fpsError = StartTraceW(&session, SESSION, &b.p);
    }
    if (fpsError != ERROR_SUCCESS) {
        session = 0;
        return;
    }
    enable(DXGI, 42);
    enable(D3D9, 1);
    EVENT_TRACE_LOGFILEW log;
    ZeroMemory(&log, sizeof(log));
    log.LoggerName = SESSION;
    log.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD;
    log.EventRecordCallback = onEvent;
    consumer = OpenTraceW(&log);
    if (consumer != (TRACEHANDLE)-1) thread = CreateThread(nullptr, 0, pump, nullptr, 0, nullptr);
}

// ---------- Видеокарта: NVIDIA — через nvml.dll из System32, остальные — LibreHardwareMonitor или счётчики Windows ----------
typedef void* NvDev;
struct NvUtil {
    unsigned gpu, mem;
};
struct NvMem {
    unsigned long long total, free_, used;
};
static HMODULE nvml = nullptr;
static NvDev nvdev = nullptr;
static int (*nvLoad)(NvDev, NvUtil*) = nullptr;
static int (*nvTemp)(NvDev, int, unsigned*) = nullptr;
static int (*nvClock)(NvDev, int, unsigned*) = nullptr;
static int (*nvPower)(NvDev, unsigned*) = nullptr;
static int (*nvFan)(NvDev, unsigned*) = nullptr;
static int (*nvMem)(NvDev, NvMem*) = nullptr;
static PDH_HQUERY query = nullptr;
static PDH_HCOUNTER counter = nullptr;
template <class F>
static void bind(F& f, const char* name) {
    f = (F)(void*)GetProcAddress(nvml, name);
}
static void gpuStart() {
    if (!nvml) nvml = LoadLibraryExW(L"nvml.dll", nullptr, 0x00000800 /* только System32 */);
    if (nvml && !nvdev) {
        int (*init)() = nullptr;
        int (*get)(unsigned, NvDev*) = nullptr;
        bind(init, "nvmlInit_v2");
        bind(get, "nvmlDeviceGetHandleByIndex_v2");
        bind(nvLoad, "nvmlDeviceGetUtilizationRates");
        bind(nvTemp, "nvmlDeviceGetTemperature");
        bind(nvClock, "nvmlDeviceGetClockInfo");
        bind(nvPower, "nvmlDeviceGetPowerUsage");
        bind(nvFan, "nvmlDeviceGetFanSpeed");
        bind(nvMem, "nvmlDeviceGetMemoryInfo");
        if (!init || !get || init() != 0 || get(0, &nvdev) != 0) nvdev = nullptr;
    }
}
static void gpuRead(double* v) {
    if (nvdev) {
        NvUtil u;
        NvMem m;
        unsigned x;
        if (nvLoad && nvLoad(nvdev, &u) == 0) v[M_GPU] = u.gpu;
        if (nvTemp && nvTemp(nvdev, 0, &x) == 0) v[M_TEMP] = x;
        if (nvClock && nvClock(nvdev, 0, &x) == 0) v[M_GCLK] = x;
        if (nvPower && nvPower(nvdev, &x) == 0) v[M_GPWR] = x / 1000.0;
        if (nvFan && nvFan(nvdev, &x) == 0) v[M_GFAN] = x;
        if (nvMem && nvMem(nvdev, &m) == 0) v[M_VRAM] = m.used / 1073741824.0;
        return;
    }
    if (v[M_GPU] >= 0) return;  // уже получено из LibreHardwareMonitor — дорогой счётчик не нужен
    if (!query && PdhOpenQueryW(nullptr, 0, &query) == ERROR_SUCCESS) {
        if (PdhAddEnglishCounterW(query, L"\\GPU Engine(*engtype_3D)\\Utilization Percentage", 0, &counter) != ERROR_SUCCESS) counter = nullptr;
        PdhCollectQueryData(query);
        return;
    }
    if (!counter) return;
    PdhCollectQueryData(query);
    DWORD bytes = 0, n = 0;
    PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &n, nullptr);
    if (!bytes) return;
    std::vector<BYTE> buf(bytes);
    PDH_FMT_COUNTERVALUE_ITEM_W* it = (PDH_FMT_COUNTERVALUE_ITEM_W*)&buf[0];
    if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &n, it) != ERROR_SUCCESS) return;
    double sum = 0;
    for (DWORD i = 0; i < n; ++i) sum += it[i].FmtValue.doubleValue;
    v[M_GPU] = std::min(sum, 100.0);
}

// ---------- Датчики из LibreHardwareMonitor: http://127.0.0.1:8085/data.json ----------
static bool httpGet(std::string& out) {
    out.clear();
    HINTERNET ses = WinHttpOpen(L"SysMon", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0);
    if (!ses) return false;
    WinHttpSetTimeouts(ses, 300, 300, 500, 500);
    HINTERNET con = WinHttpConnect(ses, L"127.0.0.1", 8085, 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", L"/data.json", nullptr, nullptr, nullptr, 0) : nullptr;
    if (req && WinHttpSendRequest(req, nullptr, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(req, nullptr)) {
        char chunk[4096];
        DWORD got = 0;
        while (out.size() < 2000000 && WinHttpReadData(req, chunk, sizeof(chunk), &got) && got) out.append(chunk, got);
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return !out.empty();
}
static std::string field(const std::string& obj, const char* key) {
    std::string k = std::string("\"") + key + "\"";
    size_t p = obj.find(k);
    if (p == std::string::npos) return "";
    p = obj.find('"', obj.find(':', p + k.size()));
    if (p == std::string::npos) return "";
    size_t q = obj.find('"', p + 1);
    return q == std::string::npos ? "" : obj.substr(p + 1, q - p - 1);
}
static bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
// Разбор ответа: у каждого датчика есть SensorId вида /intelcpu/0/temperature/0, название и значение «52,0 °C»
static void parseSensors(const std::string& js, double* v) {
    bool cpuMain = false;
    for (size_t p = js.find("\"SensorId\""); p != std::string::npos; p = js.find("\"SensorId\"", p + 10)) {
        size_t a = js.rfind('{', p), b = js.find('}', p);
        if (a == std::string::npos || b == std::string::npos) continue;
        std::string o = js.substr(a, b - a), id = field(o, "SensorId"), name = field(o, "Text"), text = field(o, "Value");
        if (text.empty() || !((text[0] >= '0' && text[0] <= '9'))) continue;
        std::replace(text.begin(), text.end(), ',', '.');
        double x = std::atof(text.c_str());
        bool cpu = has(id, "cpu/"), gpu = has(id, "/gpu"), disk = has(id, "/nvme/") || has(id, "/ssd/") || has(id, "/hdd/");
        if (has(id, "/temperature/")) {
            if (cpu && (has(name, "Package") || has(name, "Tctl"))) v[M_CTEMP] = x, cpuMain = true;
            else if (cpu && !cpuMain && v[M_CTEMP] < 0) v[M_CTEMP] = x;
            if (gpu && has(name, "GPU Core")) v[M_TEMP] = x;
            if (disk && v[M_SSD] < 0) v[M_SSD] = x;
        } else if (has(id, "/clock/")) {
            if (cpu && !has(name, "Bus")) v[M_CCLK] = std::max(v[M_CCLK], x);
            if (gpu && has(name, "GPU Core")) v[M_GCLK] = x;
        } else if (has(id, "/power/")) {
            if (cpu && has(name, "Package")) v[M_CPWR] = x;
            if (gpu && has(name, "Package")) v[M_GPWR] = x;
        } else if (has(id, "/load/")) {
            if (gpu && has(name, "GPU Core")) v[M_GPU] = x;
        } else if (has(id, "/fan/")) {
            if (!gpu && x > 0) v[M_FAN] = std::max(v[M_FAN], x);
        }
    }
}

// ---------- Фоновый поток опроса ----------
static CRITICAL_SECTION lock;
static HANDLE stopEvent = nullptr, worker = nullptr;
static double shared[M_COUNT];
static bool sharedSensors = false;
static ULONGLONG u64(const FILETIME& f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; }
static DWORD WINAPI sampleLoop(LPVOID) {
    gpuStart();
    ULONGLONG idle0 = 0, all0 = 0;
    DWORD t0 = GetTickCount(), nextHttp = 0;
    double sensor[M_COUNT];
    bool ok = false;
    for (int i = 0; i < M_COUNT; ++i) sensor[i] = -1;
    do {
        DWORD now = GetTickCount();
        if ((LONG)(now - nextHttp) >= 0) {
            std::string js;
            for (int i = 0; i < M_COUNT; ++i) sensor[i] = -1;
            ok = httpGet(js);
            if (ok) parseSensors(js, sensor);
            nextHttp = now + (ok ? 2000 : 10000);  // если программы датчиков нет, проверяем редко
        }
        double v[M_COUNT];
        for (int i = 0; i < M_COUNT; ++i) v[i] = sensor[i];
        FILETIME fi, fk, fu;
        if (GetSystemTimes(&fi, &fk, &fu)) {
            ULONGLONG id = u64(fi), all = u64(fk) + u64(fu);
            if (all0 && all > all0) v[M_CPU] = 100.0 * (1.0 - (double)(id - idle0) / (double)(all - all0));
            idle0 = id;
            all0 = all;
        }
        MEMORYSTATUSEX m;
        m.dwLength = sizeof(m);
        if (GlobalMemoryStatusEx(&m)) v[M_RAM] = m.dwMemoryLoad;
        gpuRead(v);
        DWORD pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        LONG n = InterlockedExchange(&frames, 0);
        if (session && pid == target && now > t0 && n > 0) {
            v[M_FPS] = n * 1000.0 / (now - t0);
            LONG have = ftCount < 1024 ? (LONG)ftCount : 1024;
            if (have > 30) {  // 1% low: кадр, медленнее которого только 1 % последних кадров
                std::vector<float> f(ft, ft + 1024);
                std::sort(f.begin(), f.end(), [](float a, float b) { return a > b; });
                if (f[have / 100] > 0) v[M_LOW] = 1000.0 / f[have / 100];
            }
            v[M_FT] = 1000.0 / v[M_FPS];
        }
        if (pid != target) {  // другая игра или окно: статистика начинается заново
            InterlockedExchange(&ftCount, 0);
            ZeroMemory(ft, sizeof(ft));
            lastFrame = 0;
            target = pid;
        }
        t0 = now;
        EnterCriticalSection(&lock);
        for (int i = 0; i < M_COUNT; ++i) shared[i] = v[i];
        sharedSensors = ok;
        LeaveCriticalSection(&lock);
        PostMessageW(wnd, WM_APP + 1, 0, 0);
    } while (WaitForSingleObject(stopEvent, period) == WAIT_TIMEOUT);
    if (query) PdhCloseQuery(query);
    query = nullptr;
    counter = nullptr;
    return 0;
}
static void take() {  // перенести свежие значения в поток окна
    EnterCriticalSection(&lock);
    for (int i = 0; i < M_COUNT; ++i) val[i] = shared[i];
    sensorsOk = sharedSensors;
    LeaveCriticalSection(&lock);
    for (int j = 0; j < M_COUNT; ++j) {
        hist[j].push_back(val[j] < 0 ? 0 : val[j]);
        if (hist[j].size() > 60) hist[j].erase(hist[j].begin());
    }
}

// ---------- Окно ----------
static float scale() { return dpiScale(wnd) * (size == 0 ? 0.85f : (size == 1 ? 1.1f : 1.45f)); }
static void place() {
    float s = scale();
    int rows = 0;
    for (int i = 0; i < M_COUNT; ++i) rows += show[i] ? 1 : 0;
    int w = (int)((graphs ? 290 : 200) * s), h = (int)((rows * 24 + 34 + (sensorsOk ? 0 : 18)) * s);
    RECT r;
    HMONITOR mon = MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    r = mi.rcMonitor;
    int gap = (int)(12 * s);
    int x = (corner & 1) ? r.right - w - gap : r.left + gap, y = (corner & 2) ? r.bottom - h - gap : r.top + gap;
    SetWindowPos(wnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
}
static void paint(HWND h) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    Back b;
    b.ensure(dc, rc.right, rc.bottom);
    {
        G::Graphics g(b.dc);
        g.SetTextRenderingHint(G::TextRenderingHintAntiAliasGridFit);
        float s = scale(), W = (float)rc.right, y = 24 * s;
        fillRR(g, 0, 0, W, (float)rc.bottom, 0, col(0xFF0A0A0A));
        strokeRR(g, 1, 1, W - 2, (float)rc.bottom - 2, 0, col(0xFFFFFFFF), 2);
        text(g, L"SysMon · бета", 10 * s, 4 * s, W - 20 * s, 18 * s, 12 * s, false, 0xFFBBBBBB, 0);
        for (int i = 0; i < M_COUNT; ++i) {
            if (!show[i]) continue;
            std::wstring v = L"н/д";
            if (val[i] >= 0) v = fmt(i == M_VRAM || i == M_FT ? L"%.1f" : L"%.0f", val[i]) + UNIT[i];
            else if (i == M_FPS && fpsError == ERROR_ACCESS_DENIED) v = L"админ";
            text(g, NAME[i], 10 * s, y, 96 * s, 22 * s, 13 * s, false, 0xFFFFFFFF, 0);
            text(g, v, 106 * s, y, 82 * s, 22 * s, 13 * s, true, 0xFFFFFFFF, 2);
            if (graphs) {
                float x0 = 198 * s, gw = W - x0 - 10 * s, gh = 18 * s;
                double top = 100;
                for (size_t k = 0; k < hist[i].size(); ++k) top = std::max(top, hist[i][k]);
                for (size_t k = 0; k < hist[i].size(); ++k) {
                    float bh = std::max(1.0f, (float)(hist[i][k] / top) * gh), bw = gw / 60.0f;
                    fillRR(g, x0 + bw * (float)(60 - hist[i].size() + k), y + 2 * s + gh - bh, std::max(1.0f, bw - 1), bh, 0, col(0xFFFFFFFF));
                }
            }
            y += 24 * s;
        }
    }
    if (!sensorsOk) {
        G::Graphics g2(b.dc);
        float s = scale();
        text(g2, L"Датчики температуры не подключены", 10 * s, rc.bottom - 20 * s, rc.right - 20 * s, 16 * s, 11 * s, false, 0xFFBBBBBB, 0);
    }
    BitBlt(dc, 0, 0, rc.right, rc.bottom, b.dc, 0, 0, SRCCOPY);
    b.release();
    EndPaint(h, &ps);
}
static LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_PAINT) {
        paint(h);
        return 0;
    }
    if (msg == WM_APP + 1) {
        take();
        place();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static bool visible() { return wnd != nullptr; }
static void hide() {
    if (!wnd) return;
    if (worker) {
        SetEvent(stopEvent);
        WaitForSingleObject(worker, 5000);
        CloseHandle(worker);
        CloseHandle(stopEvent);
        worker = stopEvent = nullptr;
        DeleteCriticalSection(&lock);
    }
    fpsStop();
    DestroyWindow(wnd);
    wnd = nullptr;
}
static void open() {
    WNDCLASSW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"SysMonOverlay";
    RegisterClassW(&wc);
    wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName,
                          L"SysMon overlay", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, wc.hInstance, nullptr);
    if (!wnd) return;
    SetLayeredWindowAttributes(wnd, 0, (BYTE)(opacity * 255 / 100), LWA_ALPHA);
    for (int i = 0; i < M_COUNT; ++i) {
        val[i] = shared[i] = -1;
        hist[i].clear();
    }
    sensorsOk = false;
    InitializeCriticalSection(&lock);
    stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    fpsStart();
    place();
    ShowWindow(wnd, SW_SHOWNOACTIVATE);
    worker = CreateThread(nullptr, 0, sampleLoop, nullptr, 0, nullptr);
    if (worker) SetThreadPriority(worker, THREAD_PRIORITY_BELOW_NORMAL);
}
static void toggle() { visible() ? hide() : open(); }

// ---------- Настройки пользователя: [overlay] в settings.ini ----------
static void load(const std::wstring& path) {
    ini = path;
    if (ini.empty()) return;
    for (int i = 0; i < M_COUNT; ++i) show[i] = GetPrivateProfileIntW(L"overlay", KEY[i], show[i] ? 1 : 0, ini.c_str()) != 0;
    period = std::max(500, std::min(2000, (int)GetPrivateProfileIntW(L"overlay", L"period", 1000, ini.c_str())));
    graphs = GetPrivateProfileIntW(L"overlay", L"graphs", 1, ini.c_str()) != 0;
    corner = (int)GetPrivateProfileIntW(L"overlay", L"corner", 1, ini.c_str()) & 3;
    size = std::min(2, (int)GetPrivateProfileIntW(L"overlay", L"size", 1, ini.c_str()));
    opacity = std::max(40, std::min(100, (int)GetPrivateProfileIntW(L"overlay", L"opacity", 85, ini.c_str())));
}
static void save() {
    if (ini.empty()) return;
    for (int i = 0; i < M_COUNT; ++i) WritePrivateProfileStringW(L"overlay", KEY[i], show[i] ? L"1" : L"0", ini.c_str());
    WritePrivateProfileStringW(L"overlay", L"period", fmt(L"%d", period).c_str(), ini.c_str());
    WritePrivateProfileStringW(L"overlay", L"graphs", graphs ? L"1" : L"0", ini.c_str());
    WritePrivateProfileStringW(L"overlay", L"corner", fmt(L"%d", corner).c_str(), ini.c_str());
    WritePrivateProfileStringW(L"overlay", L"size", fmt(L"%d", size).c_str(), ini.c_str());
    WritePrivateProfileStringW(L"overlay", L"opacity", fmt(L"%d", opacity).c_str(), ini.c_str());
}
static void menu(HWND owner) {
    HMENU m = CreatePopupMenu();
    auto add = [&](int id, const wchar_t* t, bool on) { AppendMenuW(m, MF_STRING | (on ? MF_CHECKED : 0), id, t); };
    auto sep = [&]() { AppendMenuW(m, MF_SEPARATOR, 0, nullptr); };
    add(1, L"Включить оверлей (бета)\tCtrl+Shift+O", visible());
    sep();
    for (int i = 0; i < M_COUNT; ++i) {
        add(100 + i, NAME[i], show[i]);
        if (i == M_GFAN) AppendMenuW(m, MF_MENUBARBREAK, 0, nullptr);
    }
    add(20, L"Графики", graphs);
    sep();
    const wchar_t* c[4] = {L"Слева сверху", L"Справа сверху", L"Слева снизу", L"Справа снизу"};
    for (int i = 0; i < 4; ++i) add(30 + i, c[i], corner == i);
    sep();
    const wchar_t* z[3] = {L"Маленький", L"Средний", L"Крупный"};
    for (int i = 0; i < 3; ++i) add(40 + i, z[i], size == i);
    sep();
    add(50, L"Непрозрачность 60 %", opacity == 60);
    add(51, L"Непрозрачность 85 %", opacity == 85);
    add(52, L"Непрозрачность 100 %", opacity == 100);
    sep();
    add(60, L"Обновлять 2 раза в секунду", period == 500);
    add(61, L"Обновлять раз в секунду", period == 1000);
    add(62, L"Раз в 2 секунды (легче для ПК)", period == 2000);
    sep();
    add(70, L"Как включить температуры…", false);
    POINT p;
    GetCursorPos(&p);
    SetForegroundWindow(owner);
    int id = TrackPopupMenu(m, TPM_RETURNCMD | TPM_NONOTIFY, p.x, p.y, 0, owner, nullptr);
    DestroyMenu(m);
    if (id == 1) toggle();
    else if (id >= 100 && id < 100 + M_COUNT) show[id - 100] = !show[id - 100];
    else if (id >= 60 && id <= 62) period = id == 60 ? 500 : (id == 61 ? 1000 : 2000);
    else if (id == 70)
        MessageBoxW(owner,
                    L"1. Установите LibreHardwareMonitor (бесплатная, с подписанным драйвером PawnIO). В PowerShell:\n"
                    L"winget install LibreHardwareMonitor.LibreHardwareMonitor\n\n"
                    L"2. Запустите её от имени администратора и согласитесь установить PawnIO.\n\n"
                    L"3. Options → Remote Web Server: в настройках выберите адрес 127.0.0.1, порт 8085, затем Run.\n\n"
                    L"Некоторые античиты могут блокировать драйверы датчиков. Если игра ругается, закройте LibreHardwareMonitor.",
                    L"Температуры в оверлее", MB_OK | MB_ICONINFORMATION);
    else if (id == 20) graphs = !graphs;
    else if (id >= 30 && id < 34) corner = id - 30;
    else if (id >= 40 && id < 43) size = id - 40;
    else if (id >= 50 && id <= 52) opacity = id == 50 ? 60 : (id == 51 ? 85 : 100);
    if (wnd) {
        SetLayeredWindowAttributes(wnd, 0, (BYTE)(opacity * 255 / 100), LWA_ALPHA);
        place();
        InvalidateRect(wnd, nullptr, FALSE);
    }
    if (id) save();
}

}  // namespace ovl
