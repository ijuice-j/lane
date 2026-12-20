// ---------- phone remote ----------
// Listens on TCP port 47800 for requests from the phone app. Only Tailscale addresses
// (100.64.0.0/10) and this PC itself are answered, and every request must carry the secret key
// kept in Lane.key next to the exe. Requests:  POST /toggle  /start  /end  /mute   GET /status
// The listener thread hands each request to the window thread, which presses the Claude app's
// on-screen button through UI Automation (the same interface screen readers use).

static const USHORT kRemotePort = 47800;
static const UINT WM_REMOTE = WM_APP + 2;
enum RemoteAction { RA_STATUS, RA_TOGGLE, RA_START, RA_END, RA_MUTE };
enum RemoteResult { RR_IDLE, RR_ONCALL, RR_DONE, RR_NOCLAUDE, RR_NOBUTTON, RR_ONCALL_MUTED };

static char g_key[33];
static HWND g_hwnd;
static IUIAutomation *g_uia = nullptr;
static bool g_remoteOn = false;            // the listener is up
static volatile bool g_remoteEnabled = true;  // the user's switch in Settings

// Exact button names in the Claude app ("Talk to Claude" confirmed with no call running).
static const wchar_t *kEndNames[]   = { L"End call" };
static const wchar_t *kMuteNames[]  = { L"Turn off microphone", L"Turn on microphone" };
static const wchar_t *kStartNames[] = { L"Talk to Claude", L"Start call", L"Start voice call", L"Voice mode", L"Call Claude" };

static void LoadOrMakeKey() {
  wchar_t path[MAX_PATH]; GetModuleFileNameW(nullptr, path, MAX_PATH);
  wchar_t *dot = wcsrchr(path, L'.'); if (dot) wcscpy(dot, L".key");
  HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  if (f != INVALID_HANDLE_VALUE) {
    DWORD n = 0; ReadFile(f, g_key, 32, &n, nullptr); CloseHandle(f); g_key[n] = 0;
    if (n == 32) return;
  }
  unsigned char r[16]; BCryptGenRandom(nullptr, r, 16, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
  for (int i = 0; i < 16; i++) { static const char h[] = "0123456789abcdef"; g_key[2*i] = h[r[i] >> 4]; g_key[2*i+1] = h[r[i] & 15]; }
  g_key[32] = 0;
  f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN, nullptr);
  if (f != INVALID_HANDLE_VALUE) { DWORD n; WriteFile(f, g_key, 32, &n, nullptr); CloseHandle(f); }
}

struct FindWin { HWND best; LONG area; };
static BOOL CALLBACK EnumClaude(HWND h, LPARAM lp) {
  if (!IsWindowVisible(h) && !IsIconic(h)) return TRUE;
  if (GetWindow(h, GW_OWNER)) return TRUE;
  DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
  if (!ExeIs(pid, kVoiceExe)) return TRUE;
  RECT r; GetWindowRect(h, &r); LONG a = (r.right - r.left) * (r.bottom - r.top);
  FindWin *f = (FindWin *)lp; if (a > f->area) { f->area = a; f->best = h; }
  return TRUE;
}

// One pass over the Claude window finds every call button at once (fast), instead of one search
// per button. Chromium builds its accessibility tree on first request, so retry only if nothing shows.
struct CallUi { bool claude, onCall, muted, canStart; IUIAutomationElement *end, *start, *mute; };

static void FreeUi(CallUi &u) {
  if (u.end) u.end->Release();
  if (u.start) u.start->Release();
  if (u.mute) u.mute->Release();
  u.end = u.start = u.mute = nullptr;
}

static IUIAutomationCondition *g_callCond = nullptr;   // built once: Button AND name in (all call buttons)

static void BuildCallCondition() {
  const wchar_t *all[] = { kEndNames[0], kMuteNames[0], kMuteNames[1], kStartNames[0], kStartNames[1],
                           kStartNames[2], kStartNames[3], kStartNames[4] };
  IUIAutomationCondition *names = nullptr;
  for (const wchar_t *n : all) {
    VARIANT v; VariantInit(&v); v.vt = VT_BSTR; v.bstrVal = SysAllocString(n);
    IUIAutomationCondition *c = nullptr; g_uia->CreatePropertyCondition(UIA_NamePropertyId, v, &c); VariantClear(&v);
    if (!names) names = c;
    else { IUIAutomationCondition *o = nullptr; g_uia->CreateOrCondition(names, c, &o); names->Release(); c->Release(); names = o; }
  }
  VARIANT t; VariantInit(&t); t.vt = VT_I4; t.lVal = UIA_ButtonControlTypeId;
  IUIAutomationCondition *type = nullptr;
  g_uia->CreatePropertyCondition(UIA_ControlTypePropertyId, t, &type);
  g_uia->CreateAndCondition(type, names, &g_callCond);
  type->Release(); names->Release();
}

static bool NameIn(BSTR n, const wchar_t *const *list, int count) {
  for (int i = 0; i < count; i++) if (!wcscmp(n, list[i])) return true;
  return false;
}

static CallUi ReadCallUi() {
  CallUi u = {};
  FindWin fw = { nullptr, 0 }; EnumWindows(EnumClaude, (LPARAM)&fw);
  if (!fw.best || !g_uia) return u;
  IUIAutomationElement *root = nullptr;
  if (FAILED(g_uia->ElementFromHandle(fw.best, &root)) || !root) return u;
  u.claude = true;
  if (!g_callCond) BuildCallCondition();
  for (int tries = 0; tries < 5; tries++) {
    IUIAutomationElementArray *arr = nullptr;
    root->FindAll(TreeScope_Descendants, g_callCond, &arr);
    int n = 0; if (arr) arr->get_Length(&n);
    for (int i = 0; i < n; i++) {
      IUIAutomationElement *e = nullptr; arr->GetElement(i, &e);
      BSTR name = nullptr; e->get_CurrentName(&name);
      IUIAutomationElement **slot = nullptr;
      if (name && NameIn(name, kEndNames, 1)) { u.onCall = true; slot = &u.end; }
      else if (name && NameIn(name, kMuteNames, 2)) { u.muted = !wcscmp(name, kMuteNames[1]); slot = &u.mute; }
      else if (name) { u.canStart = true; slot = &u.start; }
      if (slot && !*slot) *slot = e; else e->Release();
      SysFreeString(name);
    }
    if (arr) arr->Release();
    if (n) break;
    Sleep(120);
  }
  root->Release();
  return u;
}

static bool Press(IUIAutomationElement *e) {
  if (!e) return false;
  IUIAutomationInvokePattern *inv = nullptr; bool ok = false;
  if (SUCCEEDED(e->GetCurrentPatternAs(UIA_InvokePatternId, IID_IUIAutomationInvokePattern, (void **)&inv)) && inv) {
    ok = SUCCEEDED(inv->Invoke()); inv->Release();
  }
  return ok;
}

static LRESULT StatusOf(const CallUi &u) {
  if (!u.claude) return RR_NOCLAUDE;
  if (u.onCall) return u.muted ? RR_ONCALL_MUTED : RR_ONCALL;
  return RR_IDLE;
}

// Runs on the window thread. Status returns the state; actions press a button and return RR_DONE.
static LRESULT DoRemote(int action) {
  CallUi u = ReadCallUi();
  LRESULT res;
  if (!u.claude) res = RR_NOCLAUDE;
  else if (action == RA_STATUS) res = StatusOf(u);
  else if (action == RA_END || (action == RA_TOGGLE && u.onCall)) res = Press(u.end) ? RR_DONE : RR_NOBUTTON;
  else if (action == RA_MUTE) res = Press(u.mute) ? RR_DONE : RR_NOBUTTON;
  else res = u.onCall ? RR_ONCALL : (Press(u.start) ? RR_DONE : RR_NOBUTTON);
  FreeUi(u);
  return res;
}

static void Reply(SOCKET c, const char *status, const char *body) {
  char buf[256]; int n = wsprintfA(buf, "HTTP/1.1 %s\r\nContent-Type: text/plain\r\nContent-Length: %d\r\nConnection: close\r\n\r\n%s",
                                   status, lstrlenA(body), body);
  send(c, buf, n, 0);
}

static bool KeyMatches(const char *req) {
  const char *p = req;
  while ((p = strchr(p, '\n')) != nullptr) {
    p++;
    if (_strnicmp(p, "X-Key:", 6) == 0) {
      p += 6; while (*p == ' ') p++;
      unsigned diff = 0;
      for (int i = 0; i < 32; i++) { if (!p[i]) return false; diff |= (unsigned)(p[i] ^ g_key[i]); }
      return diff == 0 && (p[32] == '\r' || p[32] == '\n' || p[32] == 0);
    }
  }
  return false;
}

static const char *kResultNames[] = { "idle", "on-call", "done", "no-claude", "no-button", "on-call-muted" };

static LRESULT AskWindow(int act) {
  DWORD_PTR r = RR_NOCLAUDE;
  if (!SendMessageTimeoutW(g_hwnd, WM_REMOTE, act, 0, SMTO_ABORTIFHUNG, 8000, &r)) return RR_NOCLAUDE;
  return (LRESULT)r;
}

// Presses the button, then waits (up to ~8 s) until the Claude app shows the new state, so the
// phone can show "Starting..." and switch exactly when the call has really started or ended.
static const char *RunAction(int act) {
  LRESULT before = act == RA_STATUS ? RR_NOCLAUDE : AskWindow(RA_STATUS);
  LRESULT r = AskWindow(act);
  if (act == RA_STATUS || r != RR_DONE) return r < 6 ? kResultNames[r] : "error";
  bool wasOnCall = before == RR_ONCALL || before == RR_ONCALL_MUTED;
  for (int i = 0; i < 40; i++) {
    Sleep(200);
    LRESULT now = AskWindow(RA_STATUS);
    bool onCall = now == RR_ONCALL || now == RR_ONCALL_MUTED;
    bool changed = act == RA_MUTE ? now != before : onCall != wasOnCall;
    if (changed || now == RR_NOCLAUDE) return now < 6 ? kResultNames[now] : "error";
  }
  LRESULT now = AskWindow(RA_STATUS);
  return now < 6 ? kResultNames[now] : "error";
}

// Each request gets its own short-lived thread, so a status check never waits behind a call start.
static DWORD WINAPI ClientThread(LPVOID p) {
  SOCKET c = (SOCKET)(ULONG_PTR)p;
  sockaddr_in peer; int pl = sizeof peer; getpeername(c, (sockaddr *)&peer, &pl);
  unsigned ip = ntohl(peer.sin_addr.s_addr);
  bool allowed = (ip & 0xFFC00000u) == 0x64400000u || ip == 0x7F000001u;   // Tailscale range or this PC
  DWORD to = 2000; setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, (const char *)&to, sizeof to);
  char req[2048]; int got = 0;
  while (got < (int)sizeof req - 1) {
    int r = recv(c, req + got, sizeof req - 1 - got, 0);
    if (r <= 0) break;
    got += r; req[got] = 0;
    if (strstr(req, "\r\n\r\n")) break;
  }
  req[got] = 0;
  if (!allowed) Reply(c, "403 Forbidden", "tailscale only");
  else if (!g_remoteEnabled) Reply(c, "503 Service Unavailable", "remote off");
  else if (!KeyMatches(req)) Reply(c, "401 Unauthorized", "bad key");
  else {
    int act = -1;
    if (!strncmp(req, "GET /status", 11) || !strncmp(req, "POST /status", 12)) act = RA_STATUS;
    else if (!strncmp(req, "POST /toggle", 12)) act = RA_TOGGLE;
    else if (!strncmp(req, "POST /start", 11)) act = RA_START;
    else if (!strncmp(req, "POST /end", 9)) act = RA_END;
    else if (!strncmp(req, "POST /mute", 10)) act = RA_MUTE;
    if (act < 0) Reply(c, "404 Not Found", "unknown");
    else Reply(c, "200 OK", RunAction(act));
  }
  shutdown(c, SD_BOTH); closesocket(c);
  return 0;
}

static DWORD WINAPI RemoteThread(LPVOID) {
  WSADATA w; if (WSAStartup(MAKEWORD(2, 2), &w)) return 0;
  SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_port = htons(kRemotePort); a.sin_addr.s_addr = htonl(INADDR_ANY);
  if (s == INVALID_SOCKET || bind(s, (sockaddr *)&a, sizeof a) || listen(s, 8)) return 0;
  g_remoteOn = true;
  for (;;) {
    SOCKET c = accept(s, nullptr, nullptr);
    if (c == INVALID_SOCKET) continue;
    HANDLE t = CreateThread(nullptr, 64 * 1024, ClientThread, (LPVOID)(ULONG_PTR)c, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (t) CloseHandle(t); else closesocket(c);
  }
}

static void StartRemote() {
  LoadOrMakeKey();
  CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_IUIAutomation, (void **)&g_uia);
  HANDLE t = CreateThread(nullptr, 64 * 1024, RemoteThread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
  if (t) CloseHandle(t);
}
