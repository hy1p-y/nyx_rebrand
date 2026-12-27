using System;
using System.Diagnostics;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace AotForms;

internal class Adb
{
	private string _path;

	private StringBuilder _builder;

	private Process _process;

	internal Adb(string path)
	{
		_path = path;
		_builder = new StringBuilder();
	}

	internal async Task Kill()
	{
		await Task.Run(delegate
		{
			Process[] processesByName = Process.GetProcessesByName("adb");
			Process[] array = processesByName;
			foreach (Process process in array)
			{
				process.Kill();
				process.WaitForExit();
			}
			processesByName = Process.GetProcessesByName("HD-Adb");
			Process[] array2 = processesByName;
			foreach (Process process2 in array2)
			{
				process2.Kill();
				process2.WaitForExit();
			}
		});
	}

	internal async Task<bool> Start()
	{
		return await Task.Run(delegate
		{
			ExecuteAdbCommand("kill-server");
			ExecuteAdbCommand("devices");
			_process = new Process();
			_process.StartInfo.FileName = _path;
			_process.StartInfo.Arguments = "shell \"getprop ro.secure ; /boot/android/android/system/xbin/bstk/su\"";
			_process.StartInfo.RedirectStandardOutput = true;
			_process.StartInfo.RedirectStandardError = true;
			_process.StartInfo.RedirectStandardInput = true;
			_process.StartInfo.UseShellExecute = false;
			_process.StartInfo.CreateNoWindow = true;
			_process.EnableRaisingEvents = true;
			_process.OutputDataReceived += Receiver;
			_process.ErrorDataReceived += Receiver;
			_process.Start();
			_process.BeginOutputReadLine();
			_process.BeginErrorReadLine();
			_process.StandardInput.AutoFlush = true;
			while (_builder.Length == 0)
			{
				Thread.Sleep(1);
			}
			return true;
		});
	}

	private void Receiver(object sender, DataReceivedEventArgs e)
	{
		if (e.Data != null)
		{
			_builder.AppendLine(e.Data);
		}
	}

	internal async Task<bool> IsAppRunning(string packageName)
	{
		return await Task.Run(delegate
		{
			_builder.Clear();
			_process.StandardInput.WriteLine("ps");
			while (_builder.Length == 0)
			{
				Thread.Sleep(1);
			}
			string[] array = _builder.ToString().Split(new char[2] { '\n', '\r' }, StringSplitOptions.RemoveEmptyEntries);
			string[] array2 = array;
			foreach (string text in array2)
			{
				if (text.Contains(packageName))
				{
					return true;
				}
			}
			return false;
		});
	}

	internal async Task KillApp(string packageName)
	{
		await Task.Run(delegate
		{
			ExecuteAdbCommand("shell am force-stop " + packageName);
		});
	}

	internal async Task<bool> StartApp(string packageName)
	{
		return await Task.Run(delegate
		{
			string text = "shell am start -n " + packageName + "/.MainActivity";
			ExecuteAdbCommand("shell monkey -p " + packageName + " -c android.intent.category.LAUNCHER 1");
			return true;
		});
	}

	internal async Task MinimizeApp(string packageName)
	{
		await Task.Run(delegate
		{
			ExecuteAdbCommand("shell input keyevent KEYCODE_HOME");
		});
	}

	internal async Task RestoreApp(string packageName)
	{
		await Task.Run(delegate
		{
			ExecuteAdbCommand("shell monkey -p " + packageName + " -c android.intent.category.LAUNCHER 1");
		});
	}

	private void ExecuteAdbCommand(string command)
	{
		Process process = new Process
		{
			StartInfo = new ProcessStartInfo
			{
				FileName = _path,
				Arguments = command,
				UseShellExecute = false,
				RedirectStandardOutput = true,
				RedirectStandardError = true,
				CreateNoWindow = true
			}
		};
		process.Start();
		process.WaitForExit();
	}
}
