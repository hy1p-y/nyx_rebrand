using System.Runtime.CompilerServices;

namespace System.Runtime.CompilerServices
{
    [System.AttributeUsage(System.AttributeTargets.Method, AllowMultiple = false, Inherited = false)]
    internal sealed class ModuleInitializerAttribute : System.Attribute { }
}

internal static class ModuleInit
{
    [ModuleInitializer]
    internal static void Init()
    {
        Costura.AssemblyLoader.Attach();
    }
}
