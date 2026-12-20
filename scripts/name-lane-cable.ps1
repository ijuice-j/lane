# Renames the VB-Audio Virtual Cable devices so Windows lists them as "Lane Cable" (the microphone)
# and "Lane Cable Input" (the speaker Lane plays your phone's voice into).
# Optional: Lane finds the cable under either name. Run from an administrator PowerShell.
# Run with -Undo to put the original "CABLE Output" / "CABLE Input" names back.
param([switch]$Undo)
Add-Type -TypeDefinition @"
using System; using System.Runtime.InteropServices;
[StructLayout(LayoutKind.Sequential)] public struct PK { public Guid f; public int p; }
[StructLayout(LayoutKind.Explicit, Size=16)] public struct PV { [FieldOffset(0)] public ushort vt; [FieldOffset(8)] public IntPtr ptr; }
[Guid("886d8eeb-8cf2-4446-8d02-cdba1dbdcf99"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IPropertyStore { int GetCount(out int c); int GetAt(int i, out PK k); [PreserveSig] int GetValue(ref PK k, out PV v); [PreserveSig] int SetValue(ref PK k, ref PV v); [PreserveSig] int Commit(); }
[Guid("D666063F-1587-4E43-81F1-B948E807363F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IMMDevice { int Activate(); [PreserveSig] int OpenPropertyStore(int access, out IPropertyStore ps); }
[Guid("0BD7A1BE-7A1A-44DB-8397-CC5392387B5E"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IMMDeviceCollection { int GetCount(out int n); int Item(int i, out IMMDevice d); }
[Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IMMDeviceEnumerator { [PreserveSig] int EnumAudioEndpoints(int flow, int state, out IMMDeviceCollection c); }
[ComImport, Guid("BCDE0395-E52F-467C-8E3D-C4579291692E")] class MMDE {}
public static class LaneCableNames {
  static readonly PK Desc = new PK { f = new Guid("a45c254e-df1c-4efd-8020-67d146a850e0"), p = 2 };
  public static string Rename(string from, string to) {
    var e = (IMMDeviceEnumerator)new MMDE(); IMMDeviceCollection all;
    if (e.EnumAudioEndpoints(2, 0xF, out all) != 0) return "could not list audio devices";
    int n; all.GetCount(out n); string done = "";
    for (int i = 0; i < n; i++) {
      IMMDevice d; all.Item(i, out d); IPropertyStore ro;
      if (d.OpenPropertyStore(0, out ro) != 0) continue;
      PK k = Desc; PV v; if (ro.GetValue(ref k, out v) != 0 || v.vt != 31) continue;
      if (Marshal.PtrToStringUni(v.ptr) != from) continue;
      IPropertyStore rw; int hr = d.OpenPropertyStore(2, out rw);
      if (hr != 0) return "access denied: run this from an administrator PowerShell";
      var nv = new PV { vt = 31, ptr = Marshal.StringToCoTaskMemUni(to) };
      hr = rw.SetValue(ref k, ref nv); if (hr == 0) hr = rw.Commit();
      done += (hr == 0 ? "renamed " : "failed ") + from + " -> " + to + "; ";
    }
    return done == "" ? "no device named " + from : done;
  }
}
"@
$pairs = if ($Undo) { @(@('Lane Cable', 'CABLE Output'), @('Lane Cable Input', 'CABLE Input')) }
         else       { @(@('CABLE Output', 'Lane Cable'), @('CABLE Input', 'Lane Cable Input')) }
foreach ($p in $pairs) { [LaneCableNames]::Rename($p[0], $p[1]) }
