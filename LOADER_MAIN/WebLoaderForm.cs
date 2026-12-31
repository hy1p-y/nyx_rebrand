using System;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.AccessControl;
using System.Security.Principal;
using System.Text;
using System.Threading.Tasks;
using System.Windows.Forms;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;
using Newtonsoft.Json.Linq;

namespace LOADER_MAIN;

/// <summary>
/// Nyx Panel loader window: hosts the new 454x499 WebView2 UI (ui/index.html) and
/// performs the same payload extraction + DLL injection the original loader did on
/// launch (Client.dll -> C:\Windows\Temp, AotBst.dll + cimgui.dll via remote thread).
/// </summary>
public sealed class WebLoaderForm : Form
{
    private const string EmulatorProcess = "HD-Player";
    private readonly WebView2 _web = new WebView2();
    private int _injectStarted;

    public WebLoaderForm()
    {
        Text = "Nyx Panel";
        FormBorderStyle = FormBorderStyle.None;
        AutoScaleMode = AutoScaleMode.None;
        StartPosition = FormStartPosition.CenterScreen;
        ClientSize = new Size(420, 584);
        MaximumSize = new Size(420, 584);
        MinimumSize = new Size(420, 584);
        BackColor = Color.FromArgb(9, 4, 6);
        ShowInTaskbar = true;
        KeyPreview = true;
        KeyDown += (s, e) => { if (e.KeyCode == Keys.Escape) Close(); };
        HandleCreated += (s, e) =>
        {
            // Native Windows 11 crisp rounded corners (DWMWA_WINDOW_CORNER_PREFERENCE = 33, DWMWCP_ROUND = 2)
            try
            {
                int pref = 2;
                DwmSetWindowAttribute(Handle, 33, ref pref, sizeof(int));
            }
            catch { }
        };

        _web.Dock = DockStyle.Fill;
        _web.DefaultBackgroundColor = Color.FromArgb(9, 4, 6);
        Controls.Add(_web);

        Load += async (s, e) => await InitAsync();
    }

    private async Task InitAsync()
    {
        try
        {
            string uiDir = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "ui");
            // Fresh WebView2 user-data folder every launch (old ones removed) + cache disabled,
            // so updated CSS / JS / fonts are always loaded fresh - never a stale disk cache.
            string tempRoot = Path.GetTempPath();
            try
            {
                foreach (string old in Directory.GetDirectories(tempRoot, "nyx_wv2*"))
                {
                    try { Directory.Delete(old, true); } catch { }
                }
            }
            catch { }
            string userData = Path.Combine(tempRoot, "nyx_wv2");
            CoreWebView2Environment env = await CoreWebView2Environment.CreateAsync(
                null, userData,
                new CoreWebView2EnvironmentOptions("--disable-application-cache --disk-cache-size=1"));
            await _web.EnsureCoreWebView2Async(env);

            CoreWebView2Settings st = _web.CoreWebView2.Settings;
            st.AreDefaultContextMenusEnabled = false;
            st.AreDevToolsEnabled = false;
            st.IsStatusBarEnabled = false;
            st.IsZoomControlEnabled = false;
            st.IsBuiltInErrorPageEnabled = false;

            try
            {
                await _web.CoreWebView2.CallDevToolsProtocolMethodAsync(
                    "Network.setCacheDisabled", "{\"cacheDisabled\":true}");
                await _web.CoreWebView2.CallDevToolsProtocolMethodAsync(
                    "Network.clearBrowserCache", "{}");
            }
            catch { }

            _web.CoreWebView2.SetVirtualHostNameToFolderMapping(
                "nyx.local", uiDir, CoreWebView2HostResourceAccessKind.Allow);
            _web.CoreWebView2.WebMessageReceived += OnWebMessage;
            _web.Source = new Uri("https://nyx.local/index.html?v=" + DateTime.UtcNow.Ticks);
        }
        catch (Exception ex)
        {
            // WebView2 runtime missing or failed: fall back to headless injection.
            Debug.WriteLine("WebView2 init failed: " + ex);
            RunInjectOnce();
            Close();
        }
    }

    private void OnWebMessage(object sender, CoreWebView2WebMessageReceivedEventArgs e)
    {
        try
        {
            JObject obj = JObject.Parse(e.WebMessageAsJson);
            string type = (string)obj["type"] ?? "";
            Debug.WriteLine("WebMessage: " + e.WebMessageAsJson);
            switch (type)
            {
                case "drag":
                    BeginInvoke(new Action(() =>
                    {
                        ReleaseCapture();
                        SendMessage(Handle, 0xA1 /* WM_NCLBUTTONDOWN */, (IntPtr)0x2 /* HTCAPTION */, IntPtr.Zero);
                    }));
                    break;
                case "login":
                    RunInjectOnce();
                    break;
                case "progress":
                case "hooked":
                    // page-driven splash/success state; host keeps listening for complete/close
                    break;
                case "close":
                case "complete":
                    BeginInvoke(new Action(Close));
                    break;
            }
        }
        catch
        {
            // ignore malformed messages
        }
    }

    private void RunInjectOnce()
    {
        if (System.Threading.Interlocked.Exchange(ref _injectStarted, 1) != 0) return;
        Task.Run(RunInject);
    }

    private static void RunInject()
    {
        try
        {
            string clientPath = Path.Combine("C:\\Windows\\Temp", "NyxCli.dll");
            try { if (File.Exists(clientPath)) File.Delete(clientPath); } catch { }
            ExtractEmbeddedResource("LOADER_MAIN.Client.dll", clientPath);
            // The NyxUi hook hides the old PARAXiT client menu window (igBegin "##External").
            // It has a built-in default, this file just makes the list explicit / extensible.
            try
            {
                File.WriteAllText(Path.Combine(Path.GetTempPath(), "nyxui_suppress.txt"),
                    "##External" + Environment.NewLine);
            }
            catch { }
            // NyxUi.dll is injected into HD-Player and resolves its fonts/images from
            // %TEMP%\nyx_ui_assets (it cannot see this exe's folder).
            try
            {
                string srcAssets = Path.Combine(AppContext.BaseDirectory, "ui", "assets");
                string dstAssets = Path.Combine(Path.GetTempPath(), "nyx_ui_assets");
                if (Directory.Exists(srcAssets))
                {
                    Directory.CreateDirectory(dstAssets);
                    foreach (string f in Directory.GetFiles(srcAssets))
                    {
                        try { File.Copy(f, Path.Combine(dstAssets, Path.GetFileName(f)), true); } catch { }
                    }
                }
            }
            catch { }
            InjectDll("LOADER_MAIN.AotBst.dll", "AotBst.dll");
            InjectDll("LOADER_MAIN.cimgui.dll", "cimgui.dll");
            InjectDll("LOADER_MAIN.NyxUi.dll", "NyxUi.dll");
        }
        catch (UnauthorizedAccessException ex)
        {
            Debug.WriteLine("inject failed (access): " + ex);
            try
            {
                MessageBox.Show(
                    "Access denied while writing the payload DLLs.\n\n" +
                    "An elevated run left an administrator-owned copy in C:\\Windows\\Temp (NyxCli.dll), " +
                    "or Nyx Panel is not elevated.\n" +
                    "Close Nyx Panel, right-click Nyx Panel.exe -> Run as administrator, then press Sign In again.",
                    "Nyx Panel", MessageBoxButtons.OK, MessageBoxIcon.Error);
            }
            catch { }
        }
        catch (Exception ex)
        {
            Debug.WriteLine("inject failed: " + ex);
            try
            {
                MessageBox.Show("Injection failed: " + ex.Message, "Nyx Panel",
                    MessageBoxButtons.OK, MessageBoxIcon.Error);
            }
            catch { }
        }
    }

    // HD-Player runs non-elevated; when the loader is run elevated the files it drops inherit an
    // admin-only ACL, so LoadLibraryA in HD-Player fails ("Failed to load." from AotBst).
    // Grant builtin Users read+execute on the dropped DLL so any integrity level can load it.
    private static void GrantReadAccess(string path)
    {
        try
        {
            FileSecurity sec = File.GetAccessControl(path);
            SecurityIdentifier users = new SecurityIdentifier(WellKnownSidType.BuiltinUsersSid, null);
            sec.AddAccessRule(new FileSystemAccessRule(users, FileSystemRights.ReadAndExecute, AccessControlType.Allow));
            File.SetAccessControl(path, sec);
        }
        catch { }
    }

    private static void ExtractEmbeddedResource(string resourceName, string outputPath)
    {
        Assembly asm = Assembly.GetExecutingAssembly();
        using (Stream stream = asm.GetManifestResourceStream(resourceName))
        {
            if (stream == null)
                throw new ArgumentException("Resource '" + resourceName + "' not found.");
            using (FileStream fs = new FileStream(outputPath, FileMode.Create))
            {
                byte[] buf = new byte[stream.Length];
                int read = 0;
                while (read < buf.Length)
                {
                    int n = stream.Read(buf, read, buf.Length - read);
                    if (n <= 0) break;
                    read += n;
                }
                fs.Write(buf, 0, read);
            }
        }
        GrantReadAccess(outputPath);
    }

    private static void InjectDll(string resourceName, string tempName)
    {
        string dllPath = Path.Combine(Path.GetTempPath(), tempName);
        ExtractEmbeddedResource(resourceName, dllPath);

        Process[] procs = Process.GetProcessesByName(EmulatorProcess);
        if (procs.Length == 0)
        {
            Debug.WriteLine("Waiting for " + EmulatorProcess + ".exe...");
            return;
        }
        Process proc = procs[0];
        IntPtr hProcess = OpenProcess(1082u, false, proc.Id);
        if (hProcess == IntPtr.Zero) return;
        IntPtr loadLibrary = GetProcAddress(GetModuleHandle("kernel32.dll"), "LoadLibraryA");
        byte[] pathBytes = Encoding.ASCII.GetBytes(dllPath);
        IntPtr remote = VirtualAllocEx(hProcess, IntPtr.Zero, (IntPtr)pathBytes.Length, 0x1000u, 0x04u);
        if (remote == IntPtr.Zero) return;
        WriteProcessMemory(hProcess, remote, pathBytes, (uint)pathBytes.Length, out _);
        IntPtr hThread = CreateRemoteThread(hProcess, IntPtr.Zero, IntPtr.Zero, loadLibrary, remote, 0u, IntPtr.Zero);
        if (hThread != IntPtr.Zero) CloseHandle(hThread);
        CloseHandle(hProcess);
    }

    [DllImport("dwmapi.dll")]
    private static extern int DwmSetWindowAttribute(IntPtr hwnd, int attr, ref int attrValue, int attrSize);

    [DllImport("user32.dll")]
    private static extern bool ReleaseCapture();

    [DllImport("user32.dll")]
    private static extern IntPtr SendMessage(IntPtr hWnd, int msg, IntPtr wParam, IntPtr lParam);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern IntPtr OpenProcess(uint processAccess, bool bInheritHandle, int processId);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern IntPtr GetProcAddress(IntPtr hModule, string lpProcName);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern IntPtr GetModuleHandle(string lpModuleName);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern IntPtr VirtualAllocEx(IntPtr hProcess, IntPtr lpAddress, IntPtr dwSize, uint flAllocationType, uint flProtect);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool WriteProcessMemory(IntPtr hProcess, IntPtr lpBaseAddress, byte[] lpBuffer, uint nSize, out IntPtr lpNumberOfBytesWritten);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern IntPtr CreateRemoteThread(IntPtr hProcess, IntPtr lpThreadAttribute, IntPtr dwStackSize, IntPtr lpStartAddress, IntPtr lpParameter, uint dwCreationFlags, IntPtr lpThreadId);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool CloseHandle(IntPtr hObject);
}
