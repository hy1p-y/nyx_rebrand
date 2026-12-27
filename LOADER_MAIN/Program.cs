using System;
using System.Windows.Forms;

namespace LOADER_MAIN;

internal static class Program
{
	[STAThread]
	private static void Main()
	{
		Application.EnableVisualStyles();
		Application.SetCompatibleTextRenderingDefault(defaultValue: false);
		Application.Run(new WebLoaderForm());
	}
}
