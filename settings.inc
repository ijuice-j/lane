// ---------- settings ----------
// Lane.ini next to Lane.exe keeps the user's choices. The Settings window is drawn natively with
// GDI+ (antialiased shapes and text) and exists only while it is open: GDI+, fonts and the window
// are all released on close, so Lane stays at a few MB while it runs in the tray.
#include <objidl.h>
#include <gdiplus.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <psapi.h>

static bool g_startup = false;              // a Startup\Lane.lnk exists

static void IniPath(wchar_t *p) {
  GetModuleFileNameW(nullptr, p, MAX_PATH);
  wchar_t *dot = wcsrchr(p, L'.'); if (dot) wcscpy(dot, L".ini");
}

static void StartupLink(wchar_t *p) {
  SHGetFolderPathW(nullptr, CSIDL_STARTUP, nullptr, 0, p);
  wcscat(p, L"\\Lane.lnk");
}

static void LoadSettings() {
  wchar_t ini[MAX_PATH]; IniPath(ini);
  g_paused = !GetPrivateProfileIntW(L"Lane", L"dim", 1, ini);
  g_keep = GetPrivateProfileIntW(L"Lane", L"keep", (int)(g_keep * 100 + 0.5f), ini) / 100.0f;
  g_log = GetPrivateProfileIntW(L"Lane", L"log", 0, ini) != 0;   // writes Lane.log; edit Lane.ini to turn on
  g_dimForMe = GetPrivateProfileIntW(L"Lane", L"dimforme", 1, ini) != 0;
  g_holdMs = GetPrivateProfileIntW(L"Lane", L"hold", g_holdMs, ini);
  g_upMs = GetPrivateProfileIntW(L"Lane", L"up", g_upMs, ini);
  g_remoteEnabled = GetPrivateProfileIntW(L"Lane", L"remote", 1, ini) != 0;
  cable::g_enabled = GetPrivateProfileIntW(L"Lane", L"mic", 1, ini) != 0;
  wchar_t lnk[MAX_PATH]; StartupLink(lnk);
  g_startup = GetFileAttributesW(lnk) != INVALID_FILE_ATTRIBUTES;
}

static void SaveSettings() {
  wchar_t ini[MAX_PATH]; IniPath(ini); wchar_t v[16];
  WritePrivateProfileStringW(L"Lane", L"dim", g_paused ? L"0" : L"1", ini);
  swprintf(v, 16, L"%d", (int)(g_keep * 100 + 0.5f)); WritePrivateProfileStringW(L"Lane", L"keep", v, ini);
  WritePrivateProfileStringW(L"Lane", L"dimforme", g_dimForMe ? L"1" : L"0", ini);
  swprintf(v, 16, L"%lu", g_holdMs); WritePrivateProfileStringW(L"Lane", L"hold", v, ini);
  swprintf(v, 16, L"%lu", g_upMs);   WritePrivateProfileStringW(L"Lane", L"up", v, ini);
  WritePrivateProfileStringW(L"Lane", L"remote", g_remoteEnabled ? L"1" : L"0", ini);
  WritePrivateProfileStringW(L"Lane", L"mic", cable::Enabled() ? L"1" : L"0", ini);
}

static void SetStartup(bool on) {
  wchar_t lnk[MAX_PATH]; StartupLink(lnk);
  if (!on) { DeleteFileW(lnk); g_startup = false; return; }
  wchar_t exe[MAX_PATH], dir[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH);
  wcscpy(dir, exe); wchar_t *s = wcsrchr(dir, L'\\'); if (s) *s = 0;
  IShellLinkW *sl = nullptr; IPersistFile *pf = nullptr;
  if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void **)&sl))) {
    sl->SetPath(exe); sl->SetWorkingDirectory(dir); sl->SetIconLocation(exe, 0);
    sl->SetDescription(L"Lane: Spotify dimming, phone call remote and phone mic");
    if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void **)&pf))) { pf->Save(lnk, TRUE); pf->Release(); }
    sl->Release();
  }
  g_startup = GetFileAttributesW(lnk) != INVALID_FILE_ATTRIBUTES;
}

// ---------- the window ----------
namespace ui {
using namespace Gdiplus;

static HWND g_win = nullptr;
static ULONG_PTR g_gdip = 0;
static float s = 1;                              // DPI scale
static HICON g_icon = nullptr;
static const wchar_t *g_face = L"Segoe UI";
static ULONGLONG g_copiedAt = 0; static int g_copiedId = 0;

static const ARGB PAGE = 0xFFFFFFFF, CARD = 0xFFF4F4F5, LINE = 0xFFE6E6E8, INK = 0xFF0A0A0A,
                  SOFT = 0xFF6B6B70, FAINT = 0xFF9A9AA0, RED = 0xFFDA2020, OFFTRACK = 0xFFD4D4D8;
static const int W = 760, H = 572;

enum { T_DIM = 1, T_ME, T_REMOTE, T_MIC, T_START, KEEP_DN, KEEP_UP, HOLD_DN, HOLD_UP, UP_DN, UP_UP, COPY_REMOTE, COPY_MIC };
struct Hit { RectF r; int id; };
static Hit g_hits[24]; static int g_nHits = 0;
static void AddHit(float x, float y, float w, float h, int id) {
  if (g_nHits < 24) g_hits[g_nHits++] = { RectF(x * s, y * s, w * s, h * s), id };
}

static void Round(Graphics &g, const Brush *b, const Pen *p, float x, float y, float w, float h, float r) {
  x *= s; y *= s; w *= s; h *= s; r *= s; float d = 2 * r;
  GraphicsPath path;
  path.AddArc(x, y, d, d, 180, 90); path.AddArc(x + w - d, y, d, d, 270, 90);
  path.AddArc(x + w - d, y + h - d, d, d, 0, 90); path.AddArc(x, y + h - d, d, d, 90, 90);
  path.CloseFigure();
  if (b) g.FillPath(b, &path);
  if (p) g.DrawPath(p, &path);
}

// align: 0 left, 1 centre, 2 right; text is centred vertically in the box
static void Text(Graphics &g, const wchar_t *t, float size, bool bold, ARGB c, float x, float y, float w, float h, int align = 0) {
  FontFamily fam(g_face);
  Font f(&fam, size * s, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
  SolidBrush br{Color(c)};
  StringFormat sf;
  sf.SetAlignment(align == 1 ? StringAlignmentCenter : align == 2 ? StringAlignmentFar : StringAlignmentNear);
  sf.SetLineAlignment(StringAlignmentCenter);
  sf.SetTrimming(StringTrimmingEllipsisCharacter);
  g.DrawString(t, -1, &f, RectF(x * s, y * s, w * s, h * s), &sf, &br);
}

static void Toggle(Graphics &g, float x, float y, bool on, int id) {
  SolidBrush track{Color(on ? RED : OFFTRACK)}, knob{Color(PAGE)};
  Round(g, &track, nullptr, x, y, 44, 24, 12);
  float kx = on ? x + 22 : x + 2;
  g.FillEllipse(&knob, (kx + 1) * s, (y + 3) * s, 18 * s, 18 * s);
  AddHit(x - 6, y - 8, 56, 40, id);
}

static void Circle(Graphics &g, float cx, float cy, const wchar_t *t, bool enabled, int id) {
  SolidBrush fill{Color(PAGE)}; Pen pen{Color(LINE), 1 * s};
  g.FillEllipse(&fill, (cx - 14) * s, (cy - 14) * s, 28 * s, 28 * s);
  g.DrawEllipse(&pen, (cx - 14) * s, (cy - 14) * s, 28 * s, 28 * s);
  Text(g, t, 17, false, enabled ? INK : FAINT, cx - 14, cy - 15, 28, 28, 1);
  if (enabled) AddHit(cx - 16, cy - 16, 32, 32, id);
}

static void Stepper(Graphics &g, float right, float cy, const wchar_t *value, bool enabled, int dn, int up) {
  Circle(g, right - 14, cy, L"+", enabled, up);
  Text(g, value, 14, true, enabled ? INK : FAINT, right - 100, cy - 12, 72, 24, 1);
  Circle(g, right - 114, cy, L"\u2212", enabled, dn);
}

static void Copy(Graphics &g, float right, float cy, int id) {
  bool copied = g_copiedId == id && GetTickCount64() - g_copiedAt < 1500;
  SolidBrush fill{Color(PAGE)}; Pen pen{Color(LINE), 1 * s};
  Round(g, &fill, &pen, right - 72, cy - 15, 72, 30, 15);
  Text(g, copied ? L"Copied" : L"Copy", 13, true, copied ? RED : INK, right - 72, cy - 15, 72, 30, 1);
  AddHit(right - 72, cy - 15, 72, 30, id);
}

static void Divider(Graphics &g, float x, float y, float w) {
  Pen pen{Color(LINE), 1 * s};
  g.DrawLine(&pen, (x + 16) * s, y * s, (x + w) * s, y * s);
}

static void Section(Graphics &g, const wchar_t *t, float x, float y) { Text(g, t, 11.5f, true, FAINT, x + 4, y, 340, 20); }

// A row with a title, an optional status line and a toggle on the right.
static void SwitchRow(Graphics &g, float x, float y, float w, const wchar_t *title, const wchar_t *sub, ARGB subColor, bool on, int id) {
  Text(g, title, 14.5f, true, INK, x + 16, y + 12, w - 90, 22);
  Text(g, sub, 12.5f, false, subColor, x + 16, y + 34, w - 90, 18);
  Toggle(g, x + w - 60, y + 20, on, id);
}

static void Seconds(wchar_t *b, DWORD ms) {
  if (ms == 0) { wcscpy(b, L"Instant"); return; }
  if (ms % 100 == 0) swprintf(b, 16, L"%.1f s", ms / 1000.0); else swprintf(b, 16, L"%.2f s", ms / 1000.0);
}

static void Draw(HDC dc) {
  g_nHits = 0;
  Graphics g(dc);
  g.SetSmoothingMode(SmoothingModeAntiAlias);
  g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
  g.Clear(Color(PAGE));
  SolidBrush card{Color(CARD)};
  wchar_t b[96], v[16];

  // header (the icon itself is drawn with GDI after this)
  Text(g, L"Lane", 22, true, INK, 72, 18, 300, 28);
  Text(g, L"Settings", 13, false, SOFT, 72, 44, 300, 20);

  // ---- left: Spotify dimming ----
  const float L = 24, CW = 344;
  bool dim = !g_paused;
  Section(g, L"SPOTIFY DIMMING", L, 92);
  Round(g, &card, nullptr, L, 116, CW, 284, 16);
  SwitchRow(g, L, 116, CW, L"Dim Spotify while Claude talks", dim ? L"On \u00b7 music drops when Claude speaks" : L"Off", dim ? SOFT : FAINT, dim, T_DIM);
  Divider(g, L, 180, CW - 16);
  bool me = dim && g_dimForMe;
  SwitchRow(g, L, 180, CW, L"Dim while you talk too", me ? L"On \u00b7 follows the mic Claude is using" : L"Off", me ? SOFT : FAINT, me, dim ? T_ME : 0);
  Divider(g, L, 244, CW - 16);
  Text(g, L"Dim to", 14, false, dim ? INK : FAINT, L + 16, 258, 150, 24);
  swprintf(v, 16, L"%d%%", (int)(g_keep * 100 + 0.5f)); Stepper(g, L + CW - 16, 270, v, dim, KEEP_DN, KEEP_UP);
  Divider(g, L, 296, CW - 16);
  Text(g, L"Wait before fading back", 14, false, dim ? INK : FAINT, L + 16, 310, 190, 24);
  Seconds(v, g_holdMs); Stepper(g, L + CW - 16, 322, v, dim, HOLD_DN, HOLD_UP);
  Divider(g, L, 348, CW - 16);
  Text(g, L"Fade back over", 14, false, dim ? INK : FAINT, L + 16, 362, 190, 24);
  Seconds(v, g_upMs); Stepper(g, L + CW - 16, 374, v, dim, UP_DN, UP_UP);

  // ---- left: general ----
  Section(g, L"GENERAL", L, 420);
  Round(g, &card, nullptr, L, 444, CW, 64, 16);
  SwitchRow(g, L, 444, CW, L"Start Lane with Windows", g_startup ? L"Runs in the tray when you sign in" : L"Off \u00b7 start it from the Start menu", g_startup ? SOFT : FAINT, g_startup, T_START);

  // ---- right: phone remote ----
  const float R = 392;
  Section(g, L"PHONE REMOTE \u00b7 CALL BUTTONS", R, 92);
  Round(g, &card, nullptr, R, 116, CW, 116, 16);
  bool rem = g_remoteEnabled;
  const wchar_t *rs = !rem ? L"Off" : g_remoteOn ? L"On \u00b7 start, end and mute from your phone" : L"Couldn't open port 47800";
  SwitchRow(g, R, 116, CW, L"Control calls from your phone", rs, !rem ? FAINT : g_remoteOn ? SOFT : RED, rem, T_REMOTE);
  Divider(g, R, 180, CW - 16);
  Text(g, L"Connection key", 14, false, INK, R + 16, 194, 160, 24);
  Copy(g, R + CW - 16, 206, COPY_REMOTE);

  // ---- right: phone mic ----
  Section(g, L"PHONE MIC \u00b7 LANE CABLE", R, 252);
  Round(g, &card, nullptr, R, 276, CW, 116, 16);
  bool mic = cable::Enabled(); const char *peer = cable::Peer();
  ARGB mc = FAINT;
  if (!mic) wcscpy(b, L"Off");
  else if (!cable::DriverOk()) { wcscpy(b, L"Lane Cable driver not found"); mc = RED; }
  else if (peer[0]) { swprintf(b, 96, L"Phone connected \u00b7 %hs", peer); mc = RED; }
  else { wcscpy(b, L"On \u00b7 waiting for your phone"); mc = SOFT; }
  SwitchRow(g, R, 276, CW, L"Use your phone as the PC mic", b, mc, mic, T_MIC);
  Divider(g, R, 340, CW - 16);
  Text(g, L"Connection key", 14, false, INK, R + 16, 354, 160, 24);
  Copy(g, R + CW - 16, 366, COPY_MIC);
  Text(g, L"In Claude, pick \u201cLane Cable\u201d as the microphone.", 12.5f, false, SOFT, R + 4, 400, CW, 20);

  // ---- footer ----
  Pen pen{Color(LINE), 1 * s};
  g.DrawLine(&pen, 0.0f, (H - 44) * s, W * s, (H - 44) * s);
  Text(g, L"Changes save automatically", 12, false, FAINT, 24, H - 36, 300, 28);
  PROCESS_MEMORY_COUNTERS_EX pm = {}; pm.cb = sizeof pm;
  GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&pm, sizeof pm);
  swprintf(b, 96, L"Lane is using %.1f MB", pm.PrivateUsage / 1048576.0);
  Text(g, b, 12, false, FAINT, W - 324, H - 36, 300, 28, 2);
}

static void Paint(HWND h) {
  PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
  RECT rc; GetClientRect(h, &rc);
  HDC mem = CreateCompatibleDC(dc);
  HBITMAP bm = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
  HGDIOBJ old = SelectObject(mem, bm);
  Draw(mem);
  if (g_icon) DrawIconEx(mem, (int)(24 * s), (int)(20 * s), g_icon, (int)(36 * s), (int)(36 * s), 0, nullptr, DI_NORMAL);
  BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
  SelectObject(mem, old); DeleteObject(bm); DeleteDC(mem);
  EndPaint(h, &ps);
}

static int HitAt(LPARAM lp) {
  float x = (float)(short)LOWORD(lp), y = (float)(short)HIWORD(lp);
  for (int i = 0; i < g_nHits; i++) if (g_hits[i].r.Contains(x, y)) return g_hits[i].id;
  return 0;
}

static void CopyKey(const char *key) {
  if (!OpenClipboard(g_win)) return;
  EmptyClipboard();
  HGLOBAL m = GlobalAlloc(GMEM_MOVEABLE, 33 * sizeof(wchar_t));
  if (m) {
    wchar_t *p = (wchar_t *)GlobalLock(m);
    for (int i = 0; i < 33; i++) p[i] = (wchar_t)(unsigned char)key[i];
    GlobalUnlock(m);
    if (!SetClipboardData(CF_UNICODETEXT, m)) GlobalFree(m);
  }
  CloseClipboard();
}

static void Click(int id) {
  switch (id) {
  case T_DIM:    g_paused = !g_paused; if (g_paused) Restore(); break;
  case T_ME:     g_dimForMe = !g_dimForMe; RefreshMics(); break;
  case T_REMOTE: g_remoteEnabled = !g_remoteEnabled; break;
  case T_MIC:    cable::SetEnabled(!cable::Enabled()); break;
  case T_START:  SetStartup(!g_startup); break;
  case KEEP_DN:  if (g_keep > 0.051f) g_keep -= 0.05f; break;
  case KEEP_UP:  if (g_keep < 0.899f) g_keep += 0.05f; break;
  case HOLD_DN:  if (g_holdMs > 250) g_holdMs -= 250; break;
  case HOLD_UP:  if (g_holdMs < 5000) g_holdMs += 250; break;
  case UP_DN:    g_upMs = g_upMs >= 100 ? g_upMs - 100 : 0; break;
  case UP_UP:    if (g_upMs < 5000) g_upMs += 100; break;
  case COPY_REMOTE: CopyKey(g_key); g_copiedId = id; g_copiedAt = GetTickCount64(); break;
  case COPY_MIC:    CopyKey(cable::g_key); g_copiedId = id; g_copiedAt = GetTickCount64(); break;
  default: return;
  }
  g_keep = (int)(g_keep * 100 + 0.5f) / 100.0f;
  SaveSettings();
  UpdateTip();
  InvalidateRect(g_win, nullptr, FALSE);
}

static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  switch (m) {
  case WM_PAINT: Paint(h); return 0;
  case WM_ERASEBKGND: return 1;
  case WM_LBUTTONDOWN: Click(HitAt(lp)); return 0;
  case WM_SETCURSOR:
    if (LOWORD(lp) == HTCLIENT) {
      POINT p; GetCursorPos(&p); ScreenToClient(h, &p);
      SetCursor(LoadCursorW(nullptr, HitAt(MAKELPARAM(p.x, p.y)) ? IDC_HAND : IDC_ARROW));
      return TRUE;
    }
    break;
  case WM_TIMER: InvalidateRect(h, nullptr, FALSE); return 0;   // live status while open
  case WM_DESTROY:
    KillTimer(h, 1);
    if (g_icon) { DestroyIcon(g_icon); g_icon = nullptr; }
    GdiplusShutdown(g_gdip); g_gdip = 0;
    g_win = nullptr;
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);   // give the memory back
    return 0;
  }
  return DefWindowProcW(h, m, wp, lp);
}

static void Open() {
  if (g_win) { ShowWindow(g_win, SW_RESTORE); SetForegroundWindow(g_win); return; }
  GdiplusStartupInput in; GdiplusStartup(&g_gdip, &in, nullptr);
  { FontFamily f(L"Segoe UI Variable Text"); g_face = f.IsAvailable() ? L"Segoe UI Variable Text" : L"Segoe UI"; }
  HDC sdc = GetDC(nullptr); s = GetDeviceCaps(sdc, LOGPIXELSX) / 96.0f; ReleaseDC(nullptr, sdc);
  static bool reg = false;
  HINSTANCE hi = GetModuleHandleW(nullptr);
  if (!reg) {
    WNDCLASSW wc = {}; wc.lpfnWndProc = Proc; wc.hInstance = hi; wc.lpszClassName = L"LaneSettings";
    wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(1)); wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc); reg = true;
  }
  DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
  RECT r = {0, 0, (LONG)(W * s), (LONG)(H * s)}; AdjustWindowRect(&r, style, FALSE);
  int ww = r.right - r.left, wh = r.bottom - r.top;
  RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
  g_win = CreateWindowW(L"LaneSettings", L"Lane Settings", style, wa.left + (wa.right - wa.left - ww) / 2,
                        wa.top + (wa.bottom - wa.top - wh) / 2, ww, wh, nullptr, nullptr, hi, nullptr);
  COLORREF white = RGB(255, 255, 255), ink = RGB(10, 10, 10);
  DwmSetWindowAttribute(g_win, 35 /*DWMWA_CAPTION_COLOR*/, &white, sizeof white);
  DwmSetWindowAttribute(g_win, 36 /*DWMWA_TEXT_COLOR*/, &ink, sizeof ink);
  g_icon = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON, (int)(36 * s), (int)(36 * s), 0);
  SetTimer(g_win, 1, 1000, nullptr);
  ShowWindow(g_win, SW_SHOW); SetForegroundWindow(g_win);
}

static void Refresh() { if (g_win) InvalidateRect(g_win, nullptr, FALSE); }
}  // namespace ui
