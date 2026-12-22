// Lane Cable, part of Lane: turns the phone into a PC microphone.
// The Lane phone app (Settings > Use phone as PC mic) streams the mic over TCP (Wi-Fi or Tailscale)
// to Lane, which plays it into the VB-Cable "Lane Cable Input" speaker. Windows then offers the
// other end of that cable as the "Lane Cable" microphone in Claude, Discord and every other app.
//
// Protocol (port 47810): the phone sends the 32-char key from LaneCable.key plus '\n', Lane
// answers "OK\n", then the phone sends raw 48 kHz mono 16-bit PCM until it disconnects.
// Only private-network addresses (Tailscale 100.64/10, 10/8, 172.16/12, 192.168/16) and this PC
// are accepted. A newer connection replaces an older one.
// Kept in its own namespace so its names don't clash with the call remote (remote.inc).
#include <ws2tcpip.h>
#include <audioclient.h>
#include <propsys.h>

namespace cable {

static const USHORT kPort = 47810;
static const int kRate = 48000;
static const int kRing = kRate * 2;            // 2 s of samples
static const int kMaxLag = kRate * 150 / 1000; // more than 150 ms queued: catch up
static const int kKeepLag = kRate * 60 / 1000; // ...down to 60 ms

static const PROPERTYKEY kFriendlyName = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};

// ---------- shared state ----------
static short g_ring[kRing];
static int g_head = 0, g_count = 0;            // read position, samples queued
static CRITICAL_SECTION g_lock;
static char g_key[33];
static volatile LONG g_client = 0;             // id of the live connection
static char g_peer[64] = "";
static bool g_deviceOk = false;
static volatile bool g_enabled = true;   // the user's switch in Settings
static HWND g_hwnd;
static UINT WM_STATE;

static volatile LONG g_peak = 0;               // loudest sample since TakePeak()

static void Push(const short *s, int n) {
  int peak = 0;
  for (int i = 0; i < n; i++) { int a = s[i] < 0 ? -s[i] : s[i]; if (a > peak) peak = a; }
  if (peak > g_peak) InterlockedExchange(&g_peak, peak);
  EnterCriticalSection(&g_lock);
  for (int i = 0; i < n; i++) {
    if (g_count == kRing) { g_head = (g_head + 1) % kRing; g_count--; }
    g_ring[(g_head + g_count) % kRing] = s[i]; g_count++;
  }
  if (g_count > kMaxLag) { int drop = g_count - kKeepLag; g_head = (g_head + drop) % kRing; g_count -= drop; }
  LeaveCriticalSection(&g_lock);
}

static int Pop(short *out, int n) {
  EnterCriticalSection(&g_lock);
  int got = n < g_count ? n : g_count;
  for (int i = 0; i < got; i++) out[i] = g_ring[(g_head + i) % kRing];
  g_head = (g_head + got) % kRing; g_count -= got;
  LeaveCriticalSection(&g_lock);
  for (int i = got; i < n; i++) out[i] = 0;   // nothing from the phone: silence
  return got;
}

// ---------- key ----------
static void LoadOrMakeKey() {
  wchar_t path[MAX_PATH]; GetModuleFileNameW(nullptr, path, MAX_PATH);
  wchar_t *slash = wcsrchr(path, L'\\'); if (slash) wcscpy(slash + 1, L"LaneCable.key");
  HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  if (f != INVALID_HANDLE_VALUE) {
    DWORD n = 0; ReadFile(f, g_key, 32, &n, nullptr); CloseHandle(f); g_key[n] = 0;
    if (n == 32) return;
  }
  unsigned char r[16]; BCryptGenRandom(nullptr, r, 16, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
  static const char h[] = "0123456789abcdef";
  for (int i = 0; i < 16; i++) { g_key[2*i] = h[r[i] >> 4]; g_key[2*i+1] = h[r[i] & 15]; }
  g_key[32] = 0;
  f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN, nullptr);
  if (f != INVALID_HANDLE_VALUE) { DWORD n; WriteFile(f, g_key, 32, &n, nullptr); CloseHandle(f); }
}

// ---------- audio out: ring -> "Lane Cable Input" ----------
static IMMDevice *FindCable(IMMDeviceEnumerator *en) {
  IMMDeviceCollection *col = nullptr; IMMDevice *pick = nullptr;
  if (FAILED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col))) return nullptr;
  UINT n = 0; col->GetCount(&n);
  for (UINT i = 0; i < n && !pick; i++) {
    IMMDevice *d = nullptr; if (FAILED(col->Item(i, &d))) continue;
    IPropertyStore *ps = nullptr;
    if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps))) {
      PROPVARIANT v; PropVariantInit(&v);
      if (SUCCEEDED(ps->GetValue(kFriendlyName, &v)) && v.vt == VT_LPWSTR &&
          (wcsstr(v.pwszVal, L"Lane Cable Input") || wcsstr(v.pwszVal, L"CABLE Input"))) { pick = d; d = nullptr; }
      PropVariantClear(&v); ps->Release();
    }
    if (d) d->Release();
  }
  col->Release();
  return pick;
}

static DWORD WINAPI AudioThread(LPVOID) {
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  IMMDeviceEnumerator *en = nullptr;
  CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void **)&en);
  HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  static short buf[kRate];
  for (;;) {
    IMMDevice *dev = en ? FindCable(en) : nullptr;
    IAudioClient *ac = nullptr; IAudioRenderClient *rc = nullptr;
    bool ok = false;
    if (dev && SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void **)&ac))) {
      WAVEFORMATEX wf = {}; wf.wFormatTag = WAVE_FORMAT_PCM; wf.nChannels = 1; wf.nSamplesPerSec = kRate;
      wf.wBitsPerSample = 16; wf.nBlockAlign = 2; wf.nAvgBytesPerSec = kRate * 2;
      DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
      if (SUCCEEDED(ac->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 300000 /*30 ms*/, 0, &wf, nullptr)) &&
          SUCCEEDED(ac->SetEventHandle(ev)) &&
          SUCCEEDED(ac->GetService(__uuidof(IAudioRenderClient), (void **)&rc)) &&
          SUCCEEDED(ac->Start())) ok = true;
    }
    if (g_deviceOk != ok) { g_deviceOk = ok; PostMessageW(g_hwnd, WM_STATE, 0, 0); }
    if (ok) {
      UINT32 total = 0; ac->GetBufferSize(&total);
      for (;;) {
        if (WaitForSingleObject(ev, 2000) != WAIT_OBJECT_0) break;
        UINT32 pad = 0; if (FAILED(ac->GetCurrentPadding(&pad))) break;
        UINT32 free = total - pad; if (!free) continue;
        BYTE *p = nullptr; if (FAILED(rc->GetBuffer(free, &p))) break;
        Pop(buf, (int)free); memcpy(p, buf, free * 2);
        if (FAILED(rc->ReleaseBuffer(free, 0))) break;
      }
      ac->Stop();
    }
    if (rc) rc->Release();
    if (ac) ac->Release();
    if (dev) dev->Release();
    Sleep(1500);   // device missing or changed: look again shortly
  }
}

// ---------- network in: phone -> ring ----------
static bool Allowed(const sockaddr_in &a) {
  unsigned long ip = ntohl(a.sin_addr.s_addr);
  return (ip >> 24) == 127 || (ip >> 24) == 10 || (ip & 0xFFC00000) == 0x64400000 ||
         (ip & 0xFFF00000) == 0xAC100000 || (ip & 0xFFFF0000) == 0xC0A80000;
}

struct Conn { SOCKET s; sockaddr_in addr; };

static DWORD WINAPI ClientThread(LPVOID p) {
  Conn c = *(Conn *)p; delete (Conn *)p;
  DWORD tmo = 5000; setsockopt(c.s, SOL_SOCKET, SO_RCVTIMEO, (char *)&tmo, sizeof tmo);
  char hello[34]; int got = 0;
  while (got < 33) { int r = recv(c.s, hello + got, 33 - got, 0); if (r <= 0) break; got += r; }
  volatile unsigned char diff = got == 33 ? 0 : 1;
  for (int i = 0; i < 32 && got == 33; i++) diff |= (unsigned char)(hello[i] ^ g_key[i]);
  if (diff || hello[32] != '\n') { send(c.s, "BADKEY\n", 7, 0); closesocket(c.s); return 0; }
  send(c.s, "OK\n", 3, 0);
  LONG me = InterlockedIncrement(&g_client);
  inet_ntop(AF_INET, &c.addr.sin_addr, g_peer, sizeof g_peer);
  PostMessageW(g_hwnd, WM_STATE, 0, 0);
  tmo = 3000; setsockopt(c.s, SOL_SOCKET, SO_RCVTIMEO, (char *)&tmo, sizeof tmo);
  static thread_local char buf[8192]; int carry = 0;
  for (;;) {
    int r = recv(c.s, buf + carry, sizeof buf - carry, 0);
    if (r <= 0 || g_client != me || !g_enabled) break;
    int n = carry + r, samples = n / 2;
    Push((short *)buf, samples);
    carry = n & 1; if (carry) buf[0] = buf[n - 1];
  }
  closesocket(c.s);
  if (InterlockedCompareExchange(&g_client, me + 1000000, me) == me) { g_peer[0] = 0; PostMessageW(g_hwnd, WM_STATE, 0, 0); }
  return 0;
}

static DWORD WINAPI ListenThread(LPVOID) {
  WSADATA w; WSAStartup(MAKEWORD(2, 2), &w);
  SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_port = htons(kPort); a.sin_addr.s_addr = INADDR_ANY;
  if (bind(ls, (sockaddr *)&a, sizeof a) || listen(ls, 4)) return 0;
  for (;;) {
    Conn *c = new Conn; int len = sizeof c->addr;
    c->s = accept(ls, (sockaddr *)&c->addr, &len);
    if (c->s == INVALID_SOCKET) { delete c; Sleep(200); continue; }
    if (!g_enabled || !Allowed(c->addr)) { closesocket(c->s); delete c; continue; }
    BOOL nd = TRUE; setsockopt(c->s, IPPROTO_TCP, TCP_NODELAY, (char *)&nd, sizeof nd);
    HANDLE t = CreateThread(nullptr, 0, ClientThread, c, 0, nullptr); if (t) CloseHandle(t);
  }
}

// Starts the receiver; posts `msg` to `hwnd` whenever the phone connects/disconnects or the driver appears/goes.
static void Start(HWND hwnd, UINT msg) {
  g_hwnd = hwnd; WM_STATE = msg;
  InitializeCriticalSection(&g_lock);
  LoadOrMakeKey();
  CloseHandle(CreateThread(nullptr, 0, AudioThread, nullptr, 0, nullptr));
  CloseHandle(CreateThread(nullptr, 0, ListenThread, nullptr, 0, nullptr));
}

// How loud the phone's mic was since the last call, 0 to 1.
static float TakePeak() { return InterlockedExchange(&g_peak, 0) / 32768.0f; }

// Is this capture device the microphone end of the cable?
static bool IsCableMic(IMMDevice *d) {
  IPropertyStore *ps = nullptr; bool yes = false;
  if (FAILED(d->OpenPropertyStore(STGM_READ, &ps))) return false;
  PROPVARIANT v; PropVariantInit(&v);
  if (SUCCEEDED(ps->GetValue(kFriendlyName, &v)) && v.vt == VT_LPWSTR)
    yes = wcsstr(v.pwszVal, L"Lane Cable") || wcsstr(v.pwszVal, L"CABLE Output");
  PropVariantClear(&v); ps->Release();
  return yes;
}

static bool DriverOk() { return g_deviceOk; }
static bool Enabled() { return g_enabled; }
static void SetEnabled(bool on) {
  g_enabled = on;
  if (!on) { InterlockedIncrement(&g_client); g_peer[0] = 0; }   // drops the phone that is connected now
  PostMessageW(g_hwnd, WM_STATE, 0, 0);
}
static const char *Peer() { return g_peer; }   // empty when no phone is connected

}  // namespace cable
