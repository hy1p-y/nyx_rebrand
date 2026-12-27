using System.CodeDom.Compiler;
using System.Configuration;
using System.Diagnostics;
using System.Runtime.CompilerServices;

namespace LOADER_MAIN.Properties;

[CompilerGenerated]
[GeneratedCode("Microsoft.VisualStudio.Editors.SettingsDesigner.SettingsSingleFileGenerator", "17.10.0.0")]
internal sealed class Settings : ApplicationSettingsBase
{
	private static Settings defaultInstance = (Settings)SettingsBase.Synchronized(new Settings());

	public static Settings Default => defaultInstance;

	[UserScopedSetting]
	[DebuggerNonUserCode]
	[DefaultSettingValue("")]
	public string usernametl
	{
		get
		{
			return (string)this["usernametl"];
		}
		set
		{
			this["usernametl"] = value;
		}
	}

	[UserScopedSetting]
	[DebuggerNonUserCode]
	[DefaultSettingValue("")]
	public string passnametl
	{
		get
		{
			return (string)this["passnametl"];
		}
		set
		{
			this["passnametl"] = value;
		}
	}

	[UserScopedSetting]
	[DebuggerNonUserCode]
	[DefaultSettingValue("")]
	public string Reseller
	{
		get
		{
			return (string)this["Reseller"];
		}
		set
		{
			this["Reseller"] = value;
		}
	}

	[UserScopedSetting]
	[DebuggerNonUserCode]
	[DefaultSettingValue("")]
	public string Expiry
	{
		get
		{
			return (string)this["Expiry"];
		}
		set
		{
			this["Expiry"] = value;
		}
	}
}
