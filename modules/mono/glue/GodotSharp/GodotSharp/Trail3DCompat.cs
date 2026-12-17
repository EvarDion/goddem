namespace Godot;

using System;
using System.Runtime.CompilerServices;

#nullable disable
/// <summary>
/// Registers the managed wrapper for the engine's <c>Trail3D</c> node.
/// </summary>
/// <remarks>
/// Web builds skip glue generation (<c>build-godot.py</c> forces <c>--no-glue</c> on web), so
/// <c>Generated/Constructors.cs</c> has no entry for <c>Trail3D</c> even though the 4.8 engine
/// provides the class. Without it <c>ClassDB.Instantiate("Trail3D")</c> creates a native node whose
/// managed wrapper cannot be built: the failed wrap leaks the node and logs errors. This file
/// registers the wrapper from tracked source via a module initializer, the same pattern as
/// <see cref="RuntimeProfilerCompat"/>. The survivor demo talks to the node through generic
/// <c>GodotObject.Set</c>/<c>Call</c>, so only the wrapper mapping is needed - not the full
/// generated API. If the fork's glue is ever regenerated with a 4.8 editor binary, the generated
/// <c>Godot.Trail3D</c> supersedes this file and it must be deleted.
/// </remarks>
internal static class Trail3DCompat
{
    [ModuleInitializer]
    internal static void Register()
    {
        Constructors.BuiltInMethodConstructors.Add("Trail3D", ptr => new Trail3D(ptr));
    }
}

/// <summary>
/// Minimal managed wrapper for the engine's <c>Trail3D</c> node. It derives from
/// <see cref="GeometryInstance3D"/>, the deepest ancestor the checked-in bindings declare.
/// </summary>
[GodotClassName("Trail3D")]
public partial class Trail3D : GeometryInstance3D
{
    private static readonly Type CachedType = typeof(Trail3D);

    private static readonly StringName NativeName = "Trail3D";

    internal Trail3D() : this(false)
    {
        unsafe
        {
            ConstructAndInitialize(null, NativeName, CachedType, refCounted: false);
        }
    }

    internal Trail3D(IntPtr ptr) : this(false)
    {
        NativePtr = ptr;
        unsafe
        {
            ConstructAndInitialize(null, NativeName, CachedType, refCounted: false);
        }
    }

    internal Trail3D(bool memoryOwn) : base(memoryOwn) { }
}
