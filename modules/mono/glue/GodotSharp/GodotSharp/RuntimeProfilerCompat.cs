namespace Godot;

using System;
using System.Runtime.CompilerServices;
using Godot.NativeInterop;

#nullable disable
/// <summary>
/// Managed wrapper for the patched engine's <c>RuntimeProfiler</c> singleton.
/// </summary>
/// <remarks>
/// The web engine build skips glue generation (<c>build-godot.py</c> forces <c>--no-glue</c> on
/// web), so the generated <c>Generated/GodotObjects</c> and <c>Generated/Constructors.cs</c>
/// come from the upstream 4.8-rc2 desktop build and have no entry for the fork-local
/// <c>RuntimeProfiler</c> class. This file registers the wrapper from tracked source via a
/// module initializer so a rebuilt GodotSharp still resolves
/// <c>Engine.GetSingleton("RuntimeProfiler")</c>. The library talks to the singleton through
/// generic <c>GodotObject.Call</c>, so only the wrapper mapping is needed here.
/// </remarks>
internal static class RuntimeProfilerCompat
{
    [ModuleInitializer]
    internal static void Register()
    {
        Constructors.BuiltInMethodConstructors.Add("RuntimeProfiler", ptr => new RuntimeProfilerInstance(ptr));
    }
}

/// <summary>
/// Minimal managed wrapper for the engine's <c>RuntimeProfiler</c> singleton.
/// </summary>
[GodotClassName("RuntimeProfiler")]
public partial class RuntimeProfilerInstance : GodotObject
{
    private static readonly Type CachedType = typeof(RuntimeProfilerInstance);

    private static readonly StringName NativeName = "RuntimeProfiler";

    internal RuntimeProfilerInstance() : this(false)
    {
        unsafe
        {
            ConstructAndInitialize(null, NativeName, CachedType, refCounted: false);
        }
    }

    internal RuntimeProfilerInstance(IntPtr ptr) : this(false)
    {
        NativePtr = ptr;
        unsafe
        {
            ConstructAndInitialize(null, NativeName, CachedType, refCounted: false);
        }
    }

    internal RuntimeProfilerInstance(bool memoryOwn) : base(memoryOwn) { }
}
