// Lane: dims Spotify while Claude or the user speaks on a Claude voice call, then fades it back.
// Native Win32 tray app, plus a phone remote for starting/ending/muting the call (remote.inc).
// Build: see build.cmd
//
// Options (all optional):  --keep 30   percent of Spotify's volume kept while Claude talks
//                          --hold 1000 ms of Claude silence before Spotify comes back
//                          --down 50   ms to fade down (50 = instant)
//                          --up 900    ms to fade back up
//                          --threshold 0.02  how loud Claude must be to count as talking
//                          --voice claude.exe  --music Spotify.exe   which apps to watch and dim
#define WIN32_LEAN_AND_MEAN
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <winsock2.h>
#include <windows.h>
#include <bcrypt.h>
#include <uiautomation.h>
#include <string.h>
#include <shellapi.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <wchar.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>

// MinGW's headers only forward-declare the peak meter, so declare the one method we use.
struct IMeter : IUnknown { virtual HRESULT STDMETHODCALLTYPE GetPeakValue(float *peak) = 0; };
static const IID IID_IMeter = {0xC02216F6, 0x8C67, 0x4B5B, {0x9D, 0x00, 0xD0, 0x08, 0xE7, 0x3E, 0x00, 0x64}};

// ---------- settings ----------
static float g_keep = 0.30f;
static DWORD g_holdMs = 1000;
static DWORD g_downMs = 50;
static DWORD g_upMs = 900;
static float g_threshold = 0.02f;
static const wchar_t *kVoiceExe = L"claude.exe";   // whose sound counts as "Claude talking" (--voice)
static const wchar_t *kMusicExe = L"Spotify.exe";  // which app gets dimmed (--music)
static bool g_dimForMe = true;            // also dim while the user talks to Claude
static wchar_t g_voiceBuf[64], g_musicBuf[64];

static const UINT kTickMs = 50;          // check Claude's sound level 20 times a second
static const UINT kRefreshMs = 2000;     // look for new or closed audio sessions every 2 s
static const UINT WM_TRAY = WM_APP + 1, WM_CABLE = WM_APP + 20;
enum { ID_TICK = 1, ID_PAUSE = 100, ID_QUIT = 101, ID_SETTINGS = 102 };

// ---------- audio sessions ----------
struct Music { ISimpleAudioVolume *vol; float base; bool haveBase; GUID group; wchar_t id[160]; };
static const int kMax = 16;
static IMeter *g_voice[kMax]; static int g_nVoice = 0;
static IMeter *g_mic[4];      static int g_nMic = 0;    // microphones Claude is recording from right now
static bool g_micIsCable = false;                       // ...and one of them is the phone, through Lane Cable
static Music g_music[kMax];                   static int g_nMusic = 0;
static IMMDeviceEnumerator *g_enum = nullptr;

static float g_factor = 1.0f;   // 1 = full volume, g_keep = fully dimmed
static ULONGLONG g_lastVoice = 0, g_lastRefresh = 0;
static bool g_dimmed = false;   // Spotify's volume is lowered right now
static bool g_paused = false;
static GUID g_ctx;              // marks our own volume changes

static bool ExeIs(DWORD pid, const wchar_t *name) {
  if (!pid) return false;
  HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!h) return false;
  wchar_t path[MAX_PATH]; DWORD n = MAX_PATH; bool ok = false;
  if (QueryFullProcessImageNameW(h, 0, path, &n)) {
    const wchar_t *base = wcsrchr(path, L'\\');
    ok = _wcsicmp(base ? base + 1 : path, name) == 0;
  }
  CloseHandle(h);
  return ok;
}

#include "remote.inc"
#include "cable.inc"

static float g_base = 1.0f;                       // Spotify's volume before it was dimmed
static float g_claudePeak = 0, g_youPeak = 0, g_youNeed = 0;   // levels from the last check, for the log
static bool g_log = false;                        // log=1 in Lane.ini

// Appends one line to Lane.log next to the exe (levels and volumes only, never audio). Starts over at 1 MB.
static void Log(const char *fmt, ...) {
  if (!g_log) return;
  char b[256]; SYSTEMTIME t; GetLocalTime(&t);
  int n = snprintf(b, sizeof b, "%02d:%02d:%02d.%03d  ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
  va_list a; va_start(a, fmt); int m = vsnprintf(b + n, sizeof b - n - 2, fmt, a); va_end(a);
  n += m < 0 ? 0 : m > (int)sizeof b - n - 3 ? (int)sizeof b - n - 3 : m;
  b[n++] = '\r'; b[n++] = '\n';
  wchar_t path[MAX_PATH]; GetModuleFileNameW(nullptr, path, MAX_PATH);
  wchar_t *dot = wcsrchr(path, L'.'); if (dot) wcscpy(dot, L".log");
  HANDLE f = CreateFileW(path, FILE_APPEND_DATA | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return;
  if (GetFileSize(f, nullptr) > 1 << 20) SetEndOfFile(f);   // the file pointer is still at the start
  SetFilePointer(f, 0, nullptr, FILE_END);
  DWORD w; WriteFile(f, b, n, &w, nullptr); CloseHandle(f);
}

static void SetMusic(float f) {
  for (int i = 0; i < g_nMusic; i++) {
    Music &m = g_music[i];
    if (!m.haveBase) {
      // A stream that appears mid-dim starts at the dimmed volume; that is not its normal volume.
      if (g_dimmed) m.base = g_base; else { m.vol->GetMasterVolume(&m.base); g_base = m.base; }
      m.haveBase = true;
    }
    m.vol->SetMasterVolume(m.base * f, &g_ctx);
  }
  if (g_nMusic) g_dimmed = f < 1.0f;
}

// Spotify can reset its volume or open a new stream while dimmed (a track change, for example).
// Put the dimmed volume back when that happens.
static void KeepDimmed() {
  if (!g_dimmed) return;
  for (int i = 0; i < g_nMusic; i++) {
    float v = 0, want = (g_music[i].haveBase ? g_music[i].base : g_base) * g_factor;
    if (FAILED(g_music[i].vol->GetMasterVolume(&v))) continue;
    if (g_music[i].haveBase && v - want < 0.02f && want - v < 0.02f) continue;
    Log("Spotify volume was %d%% but should be %d%%: dimming it again", (int)(v * 100 + 0.5f), (int)(want * 100 + 0.5f));
    SetMusic(g_factor);
    return;
  }
}

static void ReleaseMics() {
  for (int i = 0; i < g_nMic; i++) g_mic[i]->Release();
  g_nMic = 0; g_micIsCable = false;
}

static void ReleaseAll() {
  ReleaseMics();
  for (int i = 0; i < g_nVoice; i++) g_voice[i]->Release();
  for (int i = 0; i < g_nMusic; i++) g_music[i].vol->Release();
  g_nVoice = g_nMusic = 0;
}

// Rebuild the session lists; keeps each Spotify session's saved volume across refreshes.
static void Refresh() {
  Music old[kMax]; int nOld = g_nMusic;
  for (int i = 0; i < nOld; i++) old[i] = g_music[i];
  for (int i = 0; i < g_nVoice; i++) g_voice[i]->Release();
  g_nVoice = g_nMusic = 0;

  IMMDeviceCollection *devs = nullptr;
  if (SUCCEEDED(g_enum->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devs))) {
    UINT nd = 0; devs->GetCount(&nd);
    for (UINT d = 0; d < nd; d++) {
      IMMDevice *dev = nullptr; IAudioSessionManager2 *mgr = nullptr; IAudioSessionEnumerator *se = nullptr;
      if (FAILED(devs->Item(d, &dev))) continue;
      if (SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void **)&mgr)) &&
          SUCCEEDED(mgr->GetSessionEnumerator(&se))) {
        int ns = 0; se->GetCount(&ns);
        for (int s = 0; s < ns; s++) {
          IAudioSessionControl *c = nullptr; IAudioSessionControl2 *c2 = nullptr;
          if (FAILED(se->GetSession(s, &c))) continue;
          if (SUCCEEDED(c->QueryInterface(__uuidof(IAudioSessionControl2), (void **)&c2))) {
            DWORD pid = 0; c2->GetProcessId(&pid);
            if (g_nVoice < kMax && ExeIs(pid, kVoiceExe)) {
              IMeter *m = nullptr;
              if (SUCCEEDED(c2->QueryInterface(IID_IMeter, (void **)&m))) g_voice[g_nVoice++] = m;
            } else if (g_nMusic < kMax && ExeIs(pid, kMusicExe)) {
              Music &mu = g_music[g_nMusic];
              mu.vol = nullptr; mu.haveBase = false; mu.id[0] = 0;
              LPWSTR id = nullptr;
              if (SUCCEEDED(c2->GetSessionInstanceIdentifier(&id)) && id) { wcsncpy(mu.id, id, 159); mu.id[159] = 0; CoTaskMemFree(id); }
              if (SUCCEEDED(c2->QueryInterface(__uuidof(ISimpleAudioVolume), (void **)&mu.vol))) {
                for (int o = 0; o < nOld; o++)
                  if (old[o].haveBase && wcscmp(old[o].id, mu.id) == 0) { mu.base = old[o].base; mu.haveBase = true; }
                g_nMusic++;
              }
            }
            c2->Release();
          }
          c->Release();
        }
        se->Release();
      }
      if (mgr) mgr->Release();
      dev->Release();
    }
    devs->Release();
  }
  for (int i = 0; i < nOld; i++) old[i].vol->Release();
}

// Find the microphones Claude is recording from. Only their level meters are read, never the audio.
static void RefreshMics() {
  ReleaseMics();
  if (!g_dimForMe || g_paused) return;
  IMMDeviceCollection *devs = nullptr;
  if (FAILED(g_enum->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &devs))) return;
  UINT nd = 0; devs->GetCount(&nd);
  for (UINT d = 0; d < nd && g_nMic < 4; d++) {
    IMMDevice *dev = nullptr; IAudioSessionManager2 *mgr = nullptr; IAudioSessionEnumerator *se = nullptr;
    if (FAILED(devs->Item(d, &dev))) continue;
    bool used = false;
    if (SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void **)&mgr)) &&
        SUCCEEDED(mgr->GetSessionEnumerator(&se))) {
      int ns = 0; se->GetCount(&ns);
      for (int s = 0; s < ns && !used; s++) {
        IAudioSessionControl *c = nullptr; IAudioSessionControl2 *c2 = nullptr;
        if (FAILED(se->GetSession(s, &c))) continue;
        AudioSessionState st = AudioSessionStateInactive;
        if (SUCCEEDED(c->GetState(&st)) && st == AudioSessionStateActive &&
            SUCCEEDED(c->QueryInterface(__uuidof(IAudioSessionControl2), (void **)&c2))) {
          DWORD pid = 0; c2->GetProcessId(&pid); used = ExeIs(pid, kVoiceExe);
          c2->Release();
        }
        c->Release();
      }
      se->Release();
    }
    if (mgr) mgr->Release();
    IMeter *m = nullptr;
    // The cable driver's own meter falls slowly and reads "loud" for seconds after speech ends,
    // so for the phone mic use the level of the audio Lane receives.
    if (used && cable::IsCableMic(dev)) g_micIsCable = true;
    else if (used && SUCCEEDED(dev->Activate(IID_IMeter, CLSCTX_ALL, nullptr, (void **)&m))) g_mic[g_nMic++] = m;
    dev->Release();
  }
  devs->Release();
}

// True while the user is speaking: clearly above the room's own noise level, in at least 3 of the
// last 5 checks, so key clicks and bumps don't count.
static bool UserTalking() {
  static float floor = 0.01f; static unsigned recent = 0;
  if (!g_nMic && !g_micIsCable) { recent = 0; return false; }
  float peak = g_micIsCable ? cable::TakePeak() : 0;
  for (int i = 0; i < g_nMic; i++) { float p = 0; if (SUCCEEDED(g_mic[i]->GetPeakValue(&p)) && p > peak) peak = p; }
  float least = g_micIsCable ? 0.02f : 0.03f;   // the phone is quieter and cleaner than a PC mic
  float need = floor * 3 > least ? floor * 3 : least;
  g_youPeak = peak; g_youNeed = need;
  recent = ((recent << 1) | (peak > need ? 1u : 0u)) & 31;
  if (peak < floor) floor += (peak - floor) * 0.2f;           // quieter room: adapt quickly
  else if (floor < 0.05f) floor = floor * 1.005f + 0.00001f;  // noisier room: adapt slowly
  return __builtin_popcount(recent) >= 3;
}

static void Restore() {
  if (g_factor < 1.0f) SetMusic(1.0f);
  g_factor = 1.0f;
  for (int i = 0; i < g_nMusic; i++) g_music[i].haveBase = false;
}

// Spotify's volume in the Windows mixer right now, in percent; -1 when it has no sound session.
static int MusicPercent() {
  float v = 0;
  if (!g_nMusic || FAILED(g_music[0].vol->GetMasterVolume(&v))) return -1;
  return (int)(v * 100 + 0.5f);
}

static void UpdateTip();

// Keeps the hover text's live volume current: looks 5 times a second, redraws only on a change.
static void ShowVolume(ULONGLONG now) {
  static ULONGLONG last = 0; static int shown = -2;
  if (now - last < 200) return;
  last = now;
  KeepDimmed();
  int v = MusicPercent() + (g_factor < 1.0f ? 1000 : 0);   // also when dimming ends
  if (v != shown) { shown = v; UpdateTip(); }
}

// One line when dimming starts or ends, and one a second during a call.
static void LogTick(ULONGLONG now, bool claude, bool you, bool wantLow) {
  static bool was = false; static ULONGLONG last = 0; static float c = 0, y = 0;
  if (!g_log) return;
  if (g_claudePeak > c) c = g_claudePeak;
  if (g_youPeak > y) y = g_youPeak;
  if (wantLow != was) {
    was = wantLow;
    if (wantLow) Log("DIM   %s speaking (Claude %.3f, you %.3f)", claude && you ? "both" : claude ? "Claude" : "you", g_claudePeak, g_youPeak);
    else Log("BACK  quiet for %lu ms", g_holdMs);
  }
  if (now - last < 1000) return;
  last = now;
  if (g_nMic || g_micIsCable || c > 0)
    Log("      Claude %.3f  you %.3f (needs %.3f, %s)  Spotify %d%%, %d streams%s", c, y, g_youNeed,
        g_micIsCable ? "phone mic" : g_nMic ? "PC mic" : "no mic", MusicPercent(), g_nMusic, wantLow ? "  dimmed" : "");
  c = y = 0;
}

static void Tick() {
  ULONGLONG now = GetTickCount64();
  if (now - g_lastRefresh >= kRefreshMs) { Refresh(); RefreshMics(); g_lastRefresh = now; }
  ShowVolume(now);
  if (g_paused) return;

  g_claudePeak = g_youPeak = 0;
  for (int i = 0; i < g_nVoice; i++) {
    float p = 0; if (SUCCEEDED(g_voice[i]->GetPeakValue(&p)) && p > g_claudePeak) g_claudePeak = p;
  }
  bool claude = g_claudePeak > g_threshold, you = UserTalking();
  if (claude || you) g_lastVoice = now;
  bool wantLow = g_lastVoice && now - g_lastVoice < g_holdMs;
  LogTick(now, claude, you, wantLow);
  float span = 1.0f - g_keep;
  if (wantLow && g_factor > g_keep) {
    float step = g_downMs <= kTickMs ? span : span * kTickMs / g_downMs;
    g_factor = g_factor - step < g_keep ? g_keep : g_factor - step;
    SetMusic(g_factor);
  } else if (!wantLow && g_factor < 1.0f) {
    float step = g_upMs <= kTickMs ? span : span * kTickMs / g_upMs;
    g_factor = g_factor + step > 1.0f ? 1.0f : g_factor + step;
    SetMusic(g_factor);
    if (g_factor >= 1.0f) for (int i = 0; i < g_nMusic; i++) g_music[i].haveBase = false;
  }
}

// ---------- tray ----------
static NOTIFYICONDATAW g_nid;
static UINT g_taskbarCreated;

static void UpdateTip() {
  const char *peer = cable::Peer();
  wchar_t vol[48]; int v = MusicPercent();
  if (v < 0) wcscpy(vol, L"not playing");
  else if (g_factor < 1.0f && g_nMusic && g_music[0].haveBase)
    swprintf(vol, 48, L"%d%% \u2193 dimmed from %d%%", v, (int)(g_music[0].base * 100 + 0.5f));
  else swprintf(vol, 48, L"%d%%", v);
  swprintf(g_nid.szTip, 128, L"Spotify now: %ls\nLane: %ls \u00b7 dims to %d%%\nPhone remote: %ls\nPhone mic: %ls", vol,
           g_paused ? L"paused" : L"on", (int)(g_keep * 100 + 0.5f), g_remoteOn && g_remoteEnabled ? L"on" : L"off",
           !cable::Enabled() ? L"off" : !cable::DriverOk() ? L"driver not found" : peer[0] ? L"connected" : L"waiting for your phone");
  g_nid.uFlags = NIF_TIP;
  Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

static void AddIcon(HWND hwnd) {
  g_nid.cbSize = sizeof g_nid; g_nid.hWnd = hwnd; g_nid.uID = 1;
  g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP; g_nid.uCallbackMessage = WM_TRAY;
  g_nid.hIcon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON,
                                  GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
  if (!g_nid.hIcon) g_nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
  Shell_NotifyIconW(NIM_ADD, &g_nid);
  UpdateTip();
}

#include "settings.inc"

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == g_taskbarCreated) { AddIcon(hwnd); return 0; }   // Explorer restarted
  switch (msg) {
  case WM_TIMER: Tick(); return 0;
  case WM_REMOTE: return DoRemote((int)wp);
  case WM_CABLE: UpdateTip(); ui::Refresh(); return 0;
  case WM_TRAY:
    if (LOWORD(lp) == WM_LBUTTONUP) { ui::Open(); return 0; }   // click: settings
    if (LOWORD(lp) == WM_RBUTTONUP) {                            // right-click: quick menu
      HMENU m = CreatePopupMenu();
      AppendMenuW(m, MF_STRING | MF_GRAYED, 0, g_paused ? L"Lane is paused" : L"Lane is on");
      AppendMenuW(m, MF_STRING | MF_GRAYED, 0, g_paused ? L"Spotify dimming: paused" : L"Spotify dimming: on");
      AppendMenuW(m, MF_STRING | MF_GRAYED, 0, !cable::DriverOk() ? L"Phone mic: Lane Cable driver not found"
                                              : !cable::Enabled() ? L"Phone mic: off"
                                              : cable::Peer()[0] ? L"Phone mic: connected" : L"Phone mic: waiting for your phone");
      AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
      AppendMenuW(m, MF_STRING | MF_DEFAULT, ID_SETTINGS, L"Settings\u2026");
      AppendMenuW(m, MF_STRING, ID_PAUSE, g_paused ? L"Resume dimming" : L"Pause dimming");
      AppendMenuW(m, MF_STRING, ID_QUIT, L"Quit");
      POINT pt; GetCursorPos(&pt); SetForegroundWindow(hwnd);
      TrackPopupMenu(m, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
      DestroyMenu(m);
    }
    return 0;
  case WM_COMMAND:
    if (LOWORD(wp) == ID_PAUSE) { g_paused = !g_paused; if (g_paused) Restore(); SaveSettings(); UpdateTip(); ui::Refresh(); }
    else if (LOWORD(wp) == ID_SETTINGS) ui::Open();
    else if (LOWORD(wp) == ID_QUIT) DestroyWindow(hwnd);
    return 0;
  case WM_ENDSESSION: if (wp) Restore(); return 0;
  case WM_DESTROY:
    KillTimer(hwnd, ID_TICK); Restore();
    Shell_NotifyIconW(NIM_DELETE, &g_nid);
    PostQuitMessage(0); return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

static void ParseArgs() {
  int argc = 0; LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (!argv) return;
  for (int i = 1; i + 1 < argc; i++) {
    double v = _wtof(argv[i + 1]);
    if (!wcscmp(argv[i], L"--keep") && v >= 0 && v <= 100) g_keep = (float)(v / 100);
    else if (!wcscmp(argv[i], L"--hold") && v >= 0) g_holdMs = (DWORD)v;
    else if (!wcscmp(argv[i], L"--down") && v >= 0) g_downMs = (DWORD)v;
    else if (!wcscmp(argv[i], L"--up") && v >= 0) g_upMs = (DWORD)v;
    else if (!wcscmp(argv[i], L"--threshold") && v > 0) g_threshold = (float)v;
    else if (!wcscmp(argv[i], L"--voice")) { wcsncpy(g_voiceBuf, argv[i + 1], 63); kVoiceExe = g_voiceBuf; }
    else if (!wcscmp(argv[i], L"--music")) { wcsncpy(g_musicBuf, argv[i + 1], 63); kMusicExe = g_musicBuf; }
    else continue;
    i++;
  }
  LocalFree(argv);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int) {
  HANDLE single = CreateMutexW(nullptr, TRUE, L"Local\\Lane.single");
  if (GetLastError() == ERROR_ALREADY_EXISTS) {   // already running: opening Lane again shows Settings
    HWND w = FindWindowW(L"LaneWnd", nullptr);
    if (w) { AllowSetForegroundWindow(ASFW_ANY); PostMessageW(w, WM_COMMAND, ID_SETTINGS, 0); }
    return 0;
  }
  SetProcessDPIAware();     // crisp Settings window on scaled displays
  LoadSettings();           // Lane.ini; command-line options still win
  ParseArgs();
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  CoCreateGuid(&g_ctx);
  if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void **)&g_enum))) return 1;

  g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
  WNDCLASSW wc = {}; wc.lpfnWndProc = WndProc; wc.hInstance = hInst; wc.lpszClassName = L"LaneWnd";
  RegisterClassW(&wc);
  HWND hwnd = CreateWindowW(wc.lpszClassName, L"Lane", 0, 0, 0, 0, 0, nullptr, nullptr, hInst, nullptr);
  g_hwnd = hwnd;
  StartRemote();
  cable::Start(hwnd, WM_CABLE);
  AddIcon(hwnd);
  SetTimer(hwnd, ID_TICK, kTickMs, nullptr);
  SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);   // hand back start-up memory

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }

  ReleaseAll(); g_enum->Release(); CoUninitialize();
  if (single) CloseHandle(single);
  return 0;
}
