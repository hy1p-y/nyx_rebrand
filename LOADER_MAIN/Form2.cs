using System;
using System.ComponentModel;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using AotForms;
using Guna.UI2.WinForms;
using LITEXPARTICLES;

namespace LOADER_MAIN;

public class Form2 : Form
{
	private ParticlesBy_By _particlesBy_By;

	private Color startColor = Color.Red;

	private Color endColor = Color.FromArgb(10, 10, 10);

	private int steps = 1000;

	private int currentStep = 900;

	private bool goingToEndColor = true;

	private string[] possiblePaths = new string[4] { "C:\\Program Files\\BlueStacks_msi5\\HD-Player.exe", "C:\\Program Files\\BlueStacks_nxt\\HD-Player.exe", "C:\\Program Files\\BlueStacks\\HD-Player.exe", "C:\\Program Files (x86)\\BlueStacks\\HD-Player.exe" };

	private const uint PROCESS_CREATE_THREAD = 2u;

	private const uint PROCESS_QUERY_INFORMATION = 1024u;

	private const uint PROCESS_VM_OPERATION = 8u;

	private const uint PROCESS_VM_WRITE = 32u;

	private const uint PROCESS_VM_READ = 16u;

	private const uint MEM_COMMIT = 4096u;

	private const uint PAGE_READWRITE = 4u;

	private IContainer components = null;

	private Guna2Separator guna2Separator6;

	private Guna2BorderlessForm guna2BorderlessForm1;

	private Guna2DragControl guna2DragControl1;

	private Guna2DragControl guna2DragControl2;

	private Guna2DragControl guna2DragControl3;

	private Guna2DragControl guna2DragControl4;

	private Guna2Button guna2Button1;

	private Guna2DragControl guna2DragControl5;

	private Guna2Panel guna2Panel1;

	private Guna2DragControl guna2DragControl6;

	[DllImport("kernel32.dll")]
	private static extern bool TerminateProcess(IntPtr hProcess, uint uExitCode);

	[DllImport("user32.dll", SetLastError = true)]
	private static extern IntPtr GetForegroundWindow();

	[DllImport("user32.dll", CharSet = CharSet.Auto, SetLastError = true)]
	private static extern int GetWindowText(IntPtr hWnd, StringBuilder text, int count);

	[DllImport("user32.dll", SetLastError = true)]
	private static extern bool PostMessage(IntPtr hWnd, uint Msg, IntPtr wParam, IntPtr lParam);

	public Form2()
	{
		InitializeComponent();
		_particlesBy_By = new ParticlesBy_By();
		System.Windows.Forms.Timer timer = new System.Windows.Forms.Timer
		{
			Interval = 3
		};
		timer.Tick += delegate
		{
			_particlesBy_By.UpdateParticles();
			Invalidate();
		};
		timer.Start();
	}

	public void StartAllEmulators()
	{
		string[] array = possiblePaths;
		foreach (string text in array)
		{
			if (File.Exists(text))
			{
				StartEmulator(text);
			}
			else
			{
				Console.WriteLine(text + " does not exist.");
			}
		}
	}

	private void StartEmulator(string emulatorPath)
	{
		try
		{
			Process process = Process.Start(emulatorPath, "--instance Nougat32");
			if (process != null)
			{
				Console.WriteLine("Starting emulator: " + emulatorPath);
				if (WaitForEmulatorReady(process))
				{
					Console.WriteLine(emulatorPath + " is ready.");
					OpenFreeFire(emulatorPath);
				}
				else
				{
					Console.WriteLine(emulatorPath + " did not respond in time.");
				}
			}
			else
			{
				Console.WriteLine("Failed to start emulator: " + emulatorPath);
			}
		}
		catch (Exception ex)
		{
			Console.WriteLine("Error starting emulator at " + emulatorPath + ": " + ex.Message);
		}
	}

	private bool WaitForEmulatorReady(Process emulator)
	{
		bool result = false;
		int num = 30000;
		int num2 = 1000;
		for (int i = 0; i < num; i += num2)
		{
			if (emulator.Responding)
			{
				result = true;
				break;
			}
			Thread.Sleep(num2);
		}
		return result;
	}

	private void OpenFreeFire(string emulatorPath)
	{
		string text = Path.Combine(Path.GetDirectoryName(emulatorPath), "HD-Adb.exe");
		if (IsFreeFireRunning(text))
		{
			Console.WriteLine("Free Fire is already running.");
			return;
		}
		int num = 3;
		for (int i = 0; i < num; i++)
		{
			Process process = new Process();
			process.StartInfo.FileName = text;
			process.StartInfo.Arguments = "shell monkey -p com.dts.freefireth -c android.intent.category.LAUNCHER 1";
			process.StartInfo.UseShellExecute = false;
			process.StartInfo.RedirectStandardOutput = true;
			process.StartInfo.RedirectStandardError = true;
			try
			{
				process.Start();
				process.WaitForExit();
				string text2 = process.StandardOutput.ReadToEnd();
				string text3 = process.StandardError.ReadToEnd();
				Console.WriteLine("ADB Output: " + text2);
				Console.WriteLine("ADB Error: " + text3);
				Thread.Sleep(5000);
				if (IsFreeFireRunning(text))
				{
					Console.WriteLine("Free Fire successfully opened.");
					return;
				}
				Console.WriteLine("Attempt to open Free Fire failed, retrying...");
			}
			catch (Exception ex)
			{
				Console.WriteLine("Error opening Free Fire: " + ex.Message);
			}
			Thread.Sleep(2000);
		}
		Console.WriteLine("Failed to open Free Fire after multiple attempts.");
	}

	private bool IsFreeFireRunning(string adbPath)
	{
		Process process = new Process();
		process.StartInfo.FileName = adbPath;
		process.StartInfo.Arguments = "shell pidof com.dts.freefireth";
		process.StartInfo.UseShellExecute = false;
		process.StartInfo.RedirectStandardOutput = true;
		process.StartInfo.RedirectStandardError = true;
		try
		{
			process.Start();
			string value = process.StandardOutput.ReadToEnd();
			process.WaitForExit();
			return !string.IsNullOrWhiteSpace(value);
		}
		catch (Exception ex)
		{
			Console.WriteLine("Error checking Free Fire status: " + ex.Message);
			return false;
		}
	}

	private void Form2_Load(object sender, EventArgs e)
	{
		base.WindowState = FormWindowState.Minimized;
		string path = "Client.dll";
		string text = Path.Combine("C:\\Windows\\Temp", path);
		if (File.Exists(text))
		{
			File.Delete(text);
		}
		ExtractEmbeddedResource("LOADER_MAIN.Client.dll", text);
		injectDll("LOADER_MAIN.AotBst.dll", "AotBst.dll");
		injectDll("LOADER_MAIN.cimgui.dll", "cimgui.dll");
		Environment.Exit(10);
	}

	private static void ExtractEmbeddedResource(string resourceName, string outputPath)
	{
		Assembly executingAssembly = Assembly.GetExecutingAssembly();
		using Stream stream = executingAssembly.GetManifestResourceStream(resourceName);
		if (stream == null)
		{
			throw new ArgumentException("Resource '" + resourceName + "' not found.");
		}
		using FileStream fileStream = new FileStream(outputPath, FileMode.Create);
		byte[] array = new byte[stream.Length];
		stream.Read(array, 0, array.Length);
		fileStream.Write(array, 0, array.Length);
	}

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

	[DllImport("kernel32.dll")]
	private static extern IntPtr CreateRemoteThread(IntPtr hProcess, IntPtr lpThreadAttribute, IntPtr dwStackSize, IntPtr lpStartAddress, IntPtr lpParameter, uint dwCreationFlags, IntPtr lpThreadId);

	private void injectDll(string name, string tmpname)
	{
		string text = "HD-Player";
		string text2 = Path.Combine(Path.GetTempPath(), tmpname);
		ExtractEmbeddedResource(name, text2);
		Console.WriteLine("DLL extracted successfully to: " + text2);
		Process[] processesByName = Process.GetProcessesByName(text);
		if (processesByName.Length == 0)
		{
			Console.WriteLine("Waiting for " + text + ".exe...");
			return;
		}
		Process process = processesByName[0];
		IntPtr hProcess = OpenProcess(1082u, bInheritHandle: false, process.Id);
		IntPtr procAddress = GetProcAddress(GetModuleHandle("kernel32.dll"), "LoadLibraryA");
		IntPtr intPtr = VirtualAllocEx(hProcess, IntPtr.Zero, (IntPtr)text2.Length, 4096u, 4u);
		WriteProcessMemory(hProcess, intPtr, Encoding.ASCII.GetBytes(text2), (uint)text2.Length, out var _);
		CreateRemoteThread(hProcess, IntPtr.Zero, IntPtr.Zero, procAddress, intPtr, 0u, IntPtr.Zero);
	}

	private async Task InjectCodesAndApplyBypass()
	{
		Process[] processes = Process.GetProcessesByName("HD-Player");
		if (processes.Length != 1)
		{
			UpdateProgress("OPEN YOUR EMULATOR", 10);
			return;
		}
		Process process = processes[0];
		string mainModulePath;
		try
		{
			mainModulePath = Path.GetDirectoryName(process.MainModule.FileName);
		}
		catch (Exception ex3)
		{
			Exception ex2 = ex3;
			UpdateProgress("ERROR ACCESSING MAIN MODULE PATH: " + ex2.Message, 15);
			return;
		}
		string adbPath = Path.Combine(mainModulePath, "HD-Adb.exe");
		if (!File.Exists(adbPath))
		{
			UpdateProgress("REINSTALL EMULATOR - MISSING ADB FILE", 20);
			return;
		}
		Adb adb = new Adb(adbPath);
		try
		{
			await adb.Kill();
			UpdateProgress("INJECTING CODES...", 30);
			if (!(await adb.Start()))
			{
				UpdateProgress("UNABLE TO CONNECT TO ADB SERVER", 40);
				return;
			}
			UpdateProgress("CONNECTED TO ADB SERVER!", 50);
			UpdateProgress("CHECKING FREE FIRE STATUS...", 60);
			if (!(await adb.IsAppRunning("com.dts.freefireth")))
			{
				UpdateProgress("Nyx Panel > Starting Free Fire...", 70);
				if (!(await adb.StartApp("com.dts.freefireth")))
				{
					UpdateProgress("FAILED TO START FREE FIRE...", 80);
					return;
				}
				UpdateProgress("FREE FIRE STARTED", 90);
				await Task.Delay(8000);
			}
			else
			{
				UpdateProgress("FREE FIRE IS ALREADY RUNNING", 80);
			}
			UpdateProgress("PROCESS COMPLETED SUCCESSFULLY", 100);
		}
		catch (Exception ex)
		{
			UpdateProgress("ERROR: " + ex.Message, 90);
		}
	}

	private void UpdateProgress(string statusText, int progressValue)
	{
		Invoke((MethodInvoker)delegate
		{
		});
		Task.Delay(1000).Wait();
	}

	private async void guna2Button1_Click_5(object sender, EventArgs e)
	{
		await Task.Delay(7000);
		string dllName = "Client.dll";
		string tempPath = Path.Combine("C:\\Windows\\Temp", dllName);
		if (File.Exists(tempPath))
		{
			File.Delete(tempPath);
		}
		ExtractEmbeddedResource("LOADER_MAIN.Client.dll", tempPath);
		injectDll("LOADER_MAIN.AotBst.dll", "AotBst.dll");
		injectDll("LOADER_MAIN.cimgui.dll", "cimgui.dll");
		Environment.Exit(10);
	}

	protected override void Dispose(bool disposing)
	{
		if (disposing && components != null)
		{
			components.Dispose();
		}
		base.Dispose(disposing);
	}

	private void InitializeComponent()
	{
		//IL_001d: Unknown result type (might be due to invalid IL or missing references)
		//IL_0027: Expected O, but got Unknown
		//IL_002e: Unknown result type (might be due to invalid IL or missing references)
		//IL_0038: Expected O, but got Unknown
		//IL_003f: Unknown result type (might be due to invalid IL or missing references)
		//IL_0049: Expected O, but got Unknown
		//IL_0050: Unknown result type (might be due to invalid IL or missing references)
		//IL_005a: Expected O, but got Unknown
		//IL_0061: Unknown result type (might be due to invalid IL or missing references)
		//IL_006b: Expected O, but got Unknown
		//IL_0072: Unknown result type (might be due to invalid IL or missing references)
		//IL_007c: Expected O, but got Unknown
		//IL_007d: Unknown result type (might be due to invalid IL or missing references)
		//IL_0087: Expected O, but got Unknown
		//IL_008e: Unknown result type (might be due to invalid IL or missing references)
		//IL_0098: Expected O, but got Unknown
		//IL_0099: Unknown result type (might be due to invalid IL or missing references)
		//IL_00a3: Expected O, but got Unknown
		//IL_00aa: Unknown result type (might be due to invalid IL or missing references)
		//IL_00b4: Expected O, but got Unknown
		this.components = new System.ComponentModel.Container();
		System.ComponentModel.ComponentResourceManager resources = new System.ComponentModel.ComponentResourceManager(typeof(LOADER_MAIN.Form2));
		this.guna2Separator6 = new Guna2Separator();
		this.guna2BorderlessForm1 = new Guna2BorderlessForm(this.components);
		this.guna2DragControl1 = new Guna2DragControl(this.components);
		this.guna2DragControl2 = new Guna2DragControl(this.components);
		this.guna2DragControl3 = new Guna2DragControl(this.components);
		this.guna2DragControl4 = new Guna2DragControl(this.components);
		this.guna2Button1 = new Guna2Button();
		this.guna2DragControl5 = new Guna2DragControl(this.components);
		this.guna2Panel1 = new Guna2Panel();
		this.guna2DragControl6 = new Guna2DragControl(this.components);
		base.SuspendLayout();
		((System.Windows.Forms.Control)(object)this.guna2Separator6).BackColor = System.Drawing.Color.Transparent;
		this.guna2Separator6.FillColor = System.Drawing.Color.FromArgb(128, 255, 128);
		((System.Windows.Forms.Control)(object)this.guna2Separator6).Location = new System.Drawing.Point(346, -54);
		((System.Windows.Forms.Control)(object)this.guna2Separator6).Name = "guna2Separator6";
		((System.Windows.Forms.Control)(object)this.guna2Separator6).Size = new System.Drawing.Size(376, 10);
		((System.Windows.Forms.Control)(object)this.guna2Separator6).TabIndex = 39;
		this.guna2Separator6.UseTransparentBackground = true;
		((System.Windows.Forms.Control)(object)this.guna2Separator6).Visible = false;
		this.guna2BorderlessForm1.AnimateWindow = true;
		this.guna2BorderlessForm1.AnimationType = (Guna.UI2.WinForms.Guna2BorderlessForm.AnimateWindowType)16;
		this.guna2BorderlessForm1.BorderRadius = 15;
		this.guna2BorderlessForm1.ContainerControl = this;
		this.guna2BorderlessForm1.DockIndicatorTransparencyValue = 0.6;
		this.guna2BorderlessForm1.HasFormShadow = false;
		this.guna2BorderlessForm1.ResizeForm = false;
		this.guna2BorderlessForm1.TransparentWhileDrag = true;
		this.guna2DragControl1.DockIndicatorTransparencyValue = 0.6;
		this.guna2DragControl1.UseTransparentDrag = true;
		this.guna2DragControl2.DockIndicatorTransparencyValue = 0.6;
		this.guna2DragControl2.UseTransparentDrag = true;
		this.guna2DragControl3.DockIndicatorTransparencyValue = 0.6;
		this.guna2DragControl3.UseTransparentDrag = true;
		this.guna2DragControl4.DockIndicatorTransparencyValue = 0.6;
		this.guna2DragControl4.UseTransparentDrag = true;
		this.guna2Button1.BorderColor = System.Drawing.Color.MidnightBlue;
		this.guna2Button1.BorderRadius = 10;
		this.guna2Button1.BorderThickness = 1;
		this.guna2Button1.DisabledState.BorderColor = System.Drawing.Color.DarkGray;
		this.guna2Button1.DisabledState.CustomBorderColor = System.Drawing.Color.DarkGray;
		this.guna2Button1.DisabledState.FillColor = System.Drawing.Color.FromArgb(169, 169, 169);
		this.guna2Button1.DisabledState.ForeColor = System.Drawing.Color.FromArgb(141, 141, 141);
		this.guna2Button1.FillColor = System.Drawing.Color.Transparent;
		((System.Windows.Forms.Control)(object)this.guna2Button1).Font = new System.Drawing.Font("Impact", 26.25f);
		((System.Windows.Forms.Control)(object)this.guna2Button1).ForeColor = System.Drawing.Color.White;
		((System.Windows.Forms.Control)(object)this.guna2Button1).Location = new System.Drawing.Point(13, 12);
		((System.Windows.Forms.Control)(object)this.guna2Button1).Name = "guna2Button1";
		this.guna2Button1.PressedColor = System.Drawing.Color.Red;
		((System.Windows.Forms.Control)(object)this.guna2Button1).Size = new System.Drawing.Size(180, 100);
		((System.Windows.Forms.Control)(object)this.guna2Button1).TabIndex = 41;
		((System.Windows.Forms.Control)(object)this.guna2Button1).Text = "Nyx Panel";
		((System.Windows.Forms.Control)(object)this.guna2Button1).Click += new System.EventHandler(guna2Button1_Click_5);
		this.guna2DragControl5.DockIndicatorTransparencyValue = 0.6;
		this.guna2DragControl5.UseTransparentDrag = true;
		this.guna2Panel1.BorderColor = System.Drawing.Color.MidnightBlue;
		this.guna2Panel1.BorderRadius = 10;
		this.guna2Panel1.BorderThickness = 2;
		((System.Windows.Forms.Control)(object)this.guna2Panel1).Dock = System.Windows.Forms.DockStyle.Fill;
		((System.Windows.Forms.Control)(object)this.guna2Panel1).Location = new System.Drawing.Point(0, 0);
		((System.Windows.Forms.Control)(object)this.guna2Panel1).Name = "guna2Panel1";
		((System.Windows.Forms.Control)(object)this.guna2Panel1).Size = new System.Drawing.Size(207, 125);
		((System.Windows.Forms.Control)(object)this.guna2Panel1).TabIndex = 42;
		this.guna2DragControl6.DockIndicatorTransparencyValue = 0.6;
		this.guna2DragControl6.TargetControl = (System.Windows.Forms.Control)(object)this.guna2Panel1;
		this.guna2DragControl6.UseTransparentDrag = true;
		base.AutoScaleDimensions = new System.Drawing.SizeF(6f, 13f);
		base.AutoScaleMode = System.Windows.Forms.AutoScaleMode.Font;
		this.BackColor = System.Drawing.Color.FromArgb(17, 17, 17);
		base.ClientSize = new System.Drawing.Size(207, 125);
		base.Controls.Add((System.Windows.Forms.Control)(object)this.guna2Button1);
		base.Controls.Add((System.Windows.Forms.Control)(object)this.guna2Separator6);
		base.Controls.Add((System.Windows.Forms.Control)(object)this.guna2Panel1);
		base.FormBorderStyle = System.Windows.Forms.FormBorderStyle.None;
		base.Icon = (System.Drawing.Icon)resources.GetObject("$this.Icon");
		base.Margin = new System.Windows.Forms.Padding(2);
		base.Name = "Form2";
		base.ShowIcon = false;
		base.StartPosition = System.Windows.Forms.FormStartPosition.CenterScreen;
		this.Text = "Nyx Panel";
		base.Load += new System.EventHandler(Form2_Load);
		base.ResumeLayout(false);
	}
}
