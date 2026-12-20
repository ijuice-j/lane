// Lane: dims Spotify while the Claude app's voice call is speaking, then fades it back.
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
static wchar_t g_voiceBuf[64], g_musicBuf[64];

static const UINT kTickMs = 50;          // check Claude's sound level 20 times a second
static const UINT kRefreshMs = 2000;     // look for new or closed audio sessions every 2 s
static const UINT WM_TRAY = WM_APP + 1, WM_CABLE = WM_APP + 20;
enum { ID_TICK = 1, ID_PAUSE = 100, ID_QUIT = 101, ID_SETTINGS = 102 };

// ---------- audio sessions ----------
struct Music { ISimpleAudioVolume *vol; float base; bool haveBase; GUID group; wchar_t id[160]; };
static const int kMax = 16;
static IMeter *g_voice[kMax]; static int g_nVoice = 0;
static Music g_music[kMax];                   static int g_nMusic = 0;
static IMMDeviceEnumerator *g_enum = nullptr;

static float g_factor = 1.0f;   // 1 = full volume, g_keep = fully dimmed
static ULONGLONG g_lastVoice = 0, g_lastRefresh = 0;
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

static void SetMusic(float f) {
  for (int i = 0; i < g_nMusic; i++) {
    Music &m = g_music[i];
    if (!m.haveBase) { m.vol->GetMasterVolume(&m.base); m.haveBase = true; }
    m.vol->SetMasterVolume(m.base * f, &g_ctx);
  }
}

static void ReleaseAll() {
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

static void Restore() {
  if (g_factor < 1.0f) SetMusic(1.0f);
  g_factor = 1.0f;
  for (int i = 0; i < g_nMusic; i++) g_music[i].haveBase = false;
}

static void Tick() {
  ULONGLONG now = GetTickCount64();
  if (now - g_lastRefresh >= kRefreshMs) { Refresh(); g_lastRefresh = now; }
  if (g_paused) return;

  for (int i = 0; i < g_nVoice; i++) {
    float p = 0; if (SUCCEEDED(g_voice[i]->GetPeakValue(&p)) && p > g_threshold) { g_lastVoice = now; break; }
  }
  bool wantLow = g_lastVoice && now - g_lastVoice < g_holdMs;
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
  swprintf(g_nid.szTip, 128, L"Lane: %s \u00b7 Spotify dims to %d%%\nPhone remote: %s\nPhone mic: %s",
           g_paused ? L"paused" : L"on", (int)(g_keep * 100 + 0.5f), g_remoteOn && g_remoteEnabled ? L"on" : L"off",
           !cable::Enabled() ? L"off" : !cable::DriverOk() ? L"Lane Cable driver not found" : peer[0] ? L"connected" : L"waiting for your phone");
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
