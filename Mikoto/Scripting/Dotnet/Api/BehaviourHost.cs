//    Copyright 2026 ケイト
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

using System.Linq.Expressions;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Runtime.Loader;
using System.Text.Json;

namespace Mikoto.Hosting;

/// <summary>What the engine learns about a class before creating it ( BehaviourClassInfo ).</summary>
[StructLayout(LayoutKind.Sequential)]
internal struct BehaviourClassAbi
{
    public ulong Messages;
    public int ExecutionOrder;
    public byte ExecuteInEditMode;
}

/// <summary>The host's entry points, filled by Bind for DotnetBehaviourRuntime.cc ( same layout ).</summary>
[StructLayout(LayoutKind.Sequential)]
internal unsafe struct BehaviourHostTable
{
    public const uint Version = 5;

    public uint Size;
    public uint HostVersion;
    public delegate* unmanaged[Cdecl]<ulong, void> EndSession;
    public delegate* unmanaged[Cdecl]<ulong, byte*, byte*, BehaviourClassAbi*, int> Describe;
    public delegate* unmanaged[Cdecl]<ulong, byte*, byte*, ActorRef*, byte*, nint> Create;
    public delegate* unmanaged[Cdecl]<nint, uint, void*, void> Send;
    public delegate* unmanaged[Cdecl]<nint, void> Release;
    public delegate* unmanaged[Cdecl]<ulong, uint, int> Tick;
    public delegate* unmanaged[Cdecl]<byte*, nint> ListClasses;
    public delegate* unmanaged[Cdecl]<nint, void> FreeText;
    public delegate* unmanaged[Cdecl]<nint, byte*, void> SetFields;
    public delegate* unmanaged[Cdecl]<nint, nint> CaptureFields;
    public delegate* unmanaged[Cdecl]<void> ReloadAssemblies;
    public delegate* unmanaged[Cdecl]<nint, byte*, byte*, nint> Invoke;
}

/// <summary>Loads a world's script assembly in its own collectible context; ScriptCore stays shared.</summary>
internal sealed class BehaviourLoadContext(string assemblyPath) : AssemblyLoadContext(isCollectible: true)
{
    // Only NuGet references need it. Without a deps.json beside the assembly the host refuses
    // to build one, and the scripts still load: they reference ScriptCore alone.
    private readonly AssemblyDependencyResolver? _resolver = CreateResolver(assemblyPath);

    private static AssemblyDependencyResolver? CreateResolver(string assemblyPath)
    {
        try
        {
            return new AssemblyDependencyResolver(assemblyPath);
        }
        catch (InvalidOperationException)
        {
            return null;
        }
    }

    internal Assembly LoadScripts(string path)
    {
        // From a stream, so a rebuild can replace the file while Play still runs the old code.
        using var assembly = File.OpenRead(path);
        var symbols = Path.ChangeExtension(path, ".pdb");

        if (!File.Exists(symbols))
        {
            return LoadFromStream(assembly);
        }

        using var pdb = File.OpenRead(symbols);
        return LoadFromStream(assembly, pdb);
    }

    protected override Assembly? Load(AssemblyName name)
    {
        var core = typeof(Behaviour).Assembly;

        if (name.Name == core.GetName().Name)
        {
            return core;
        }

        var path = _resolver?.ResolveAssemblyToPath(name);
        return path == null ? null : LoadScripts(path);
    }
}

/// <summary>A saved field of a class: its reflection and its shape.</summary>
internal sealed record SerializedField(FieldInfo Info, FieldShape Shape);

/// <summary>A behaviour or scriptable asset class: its messages as compiled calls ( behaviours ), and its saved fields.</summary>
internal sealed class BehaviourClass
{
    internal BehaviourClass(Type type)
    {
        Type = type;
        Calls = new Action<Behaviour, object?>?[BehaviourMessages.Names.Length];

        for (var index = 0; IsBehaviour && index < Calls.Length; ++index)
        {
            var method = FindMessage(type, BehaviourMessages.Names[index], BehaviourMessages.Parameters[index]);

            if (method != null)
            {
                Calls[index] = Compile(type, method);
                Messages |= 1UL << index;
            }
        }

        ExecutionOrder = type.GetCustomAttribute<ExecutionOrderAttribute>()?.Order ?? 0;
        ExecuteInEditMode = type.IsDefined(typeof(ExecuteInEditModeAttribute), inherit: true);
        OrderedFields = GetSerializedFields(type);
        Fields = OrderedFields.ToDictionary(field => field.Info.Name);
    }

    internal Type Type { get; }
    internal bool IsBehaviour => typeof(Behaviour).IsAssignableFrom(Type);
    internal Action<Behaviour, object?>?[] Calls { get; }
    internal ulong Messages { get; }
    internal int ExecutionOrder { get; }
    internal bool ExecuteInEditMode { get; }

    /// <summary>The saved fields, base class first, each class's in declaration order ( the Inspector's order ).</summary>
    internal List<SerializedField> OrderedFields { get; }
    internal Dictionary<string, SerializedField> Fields { get; }

    // Methods the engine calls by name, as they are asked for.
    private readonly Dictionary<string, MethodInfo?> _methods = new();

    /// <summary>The methods marked with ServerCall or ClientCall, those of base classes included.</summary>
    internal IEnumerable<MethodInfo> NetworkCalls => MethodsOf(Type)
        .Where(method => method.IsDefined(typeof(ServerCallAttribute)) || method.IsDefined(typeof(ClientCallAttribute)))
        .DistinctBy(method => method.Name);

    /// <summary>The class's method of this name, at any access level, or null.</summary>
    internal MethodInfo? FindMethod(string name)
    {
        if (!_methods.TryGetValue(name, out var method))
        {
            method = MethodsOf(Type).FirstOrDefault(candidate => candidate.Name == name);
            _methods.Add(name, method);
        }

        return method;
    }

    // The class's own first, then its bases' below Behaviour.
    private static IEnumerable<MethodInfo> MethodsOf(Type type)
    {
        const BindingFlags flags = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.DeclaredOnly;

        for (var current = type; current != null && current != typeof(Behaviour); current = current.BaseType)
        {
            foreach (var method in current.GetMethods(flags))
            {
                yield return method;
            }
        }
    }

    /// <summary>The class's root: the engine type its fields stop at.</summary>
    private static Type RootOf(Type type) => typeof(Behaviour).IsAssignableFrom(type) ? typeof(Behaviour) : typeof(ScriptableAsset);

    // Unity's rule: a message is any instance method with the name and parameters, at any access
    // level, declared by the class or a base class below Behaviour.
    private static MethodInfo? FindMessage(Type type, string name, Type? parameter)
    {
        var parameters = parameter == null ? Type.EmptyTypes : new[] { parameter };
        const BindingFlags flags = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.DeclaredOnly;

        for (var current = type; current != null && current != typeof(Behaviour); current = current.BaseType)
        {
            var method = current.GetMethod(name, flags, binder: null, parameters, modifiers: null);

            if (method != null && method.ReturnType == typeof(void))
            {
                return method;
            }
        }

        return null;
    }

    // ( behaviour, argument ) => ( (T)behaviour ).Message( [(P)argument] ): a direct call, not reflection.
    private static Action<Behaviour, object?> Compile(Type type, MethodInfo method)
    {
        var behaviour = Expression.Parameter(typeof(Behaviour), "behaviour");
        var argument = Expression.Parameter(typeof(object), "argument");
        var target = Expression.Convert(behaviour, type);
        var parameters = method.GetParameters();
        var call = parameters.Length == 0
            ? Expression.Call(target, method)
            : Expression.Call(target, method, Expression.Convert(argument, parameters[0].ParameterType));
        return Expression.Lambda<Action<Behaviour, object?>>(call, behaviour, argument).Compile();
    }

    // As Unity: public fields, and non-public ones marked SerializeField; never static, readonly,
    // NonSerialized, or of a type the engine cannot save.
    private static List<SerializedField> GetSerializedFields(Type type)
    {
        var levels = new List<List<SerializedField>>();
        var names = new HashSet<string>();
        const BindingFlags flags = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.DeclaredOnly;
        var root = RootOf(type);

        for (var current = type; current != null && current != root && current != typeof(object); current = current.BaseType)
        {
            var level = new List<SerializedField>();

            foreach (var field in current.GetFields(flags).OrderBy(field => field.MetadataToken))
            {
                var serialized = field.IsPublic || field.IsDefined(typeof(SerializeFieldAttribute)) || field.IsDefined(typeof(ReplicatedAttribute));

                if (!serialized || field.IsInitOnly || field.IsLiteral || field.IsDefined(typeof(NonSerializedAttribute)) || !names.Add(field.Name))
                {
                    continue;
                }

                if (FieldCodec.Shape(field.FieldType) is { } shape)
                {
                    level.Add(new SerializedField(field, shape));
                }
            }

            levels.Add(level);
        }

        levels.Reverse();
        return levels.SelectMany(level => level).ToList();
    }
}

/// <summary>One live behaviour, as the engine holds it ( a GCHandle ).</summary>
internal sealed class BehaviourRecord(Behaviour instance, BehaviourClass behaviourClass)
{
    internal Behaviour Instance { get; } = instance;
    internal BehaviourClass Class { get; } = behaviourClass;

    /// <summary>Component references set before the first message ( FieldReader ).</summary>
    internal List<Action>? Pending { get; set; }
}

/// <summary>A world's loaded script assemblies, their classes, and the scriptable assets loaded in it.</summary>
internal sealed class BehaviourSession
{
    internal Dictionary<string, (BehaviourLoadContext Context, Assembly Assembly)> Assemblies { get; } = new();
    internal Dictionary<(string Assembly, string Class), BehaviourClass?> Classes { get; } = new();
    internal Dictionary<string, ScriptableAsset?> Assets { get; } = new();
}

/// <summary>C# behaviours for the engine's behaviour system ( DotnetBehaviourRuntime.cc ).</summary>
/// <remarks>Every entry point catches: no managed exception may cross into C++.</remarks>
public static unsafe class BehaviourHost
{
    private static readonly Dictionary<ulong, BehaviourSession> Sessions = new();

    // Live behaviours by actor ( without the instance ), in creation order: GetComponent<T>.
    private static readonly Dictionary<ActorRef, List<Behaviour>> ByActor = new();

    /// <summary>The live behaviours of an actor ( its reference without the instance ).</summary>
    internal static IReadOnlyList<Behaviour> GetBehaviours(ActorRef actor) =>
        ByActor.TryGetValue(actor, out var list) ? list : Array.Empty<Behaviour>();

    // How each message's argument arrives: objects as an ActorRef ( wrapped by the type's Wrap ),
    // values as their struct, strings as their UTF-8 characters.
    private static readonly Func<nint, object?>?[] ArgumentReaders = CreateArgumentReaders();

    private static Func<nint, object?>?[] CreateArgumentReaders()
    {
        var readers = new Func<nint, object?>?[BehaviourMessages.Parameters.Length];

        for (var index = 0; index < readers.Length; ++index)
        {
            var type = BehaviourMessages.Parameters[index];

            if (type == null)
            {
                continue;
            }

            if (type == typeof(string))
            {
                readers[index] = pointer => Marshal.PtrToStringUTF8(pointer);
                continue;
            }

            // A C++ bool is one byte; Marshal would read four.
            if (type == typeof(bool))
            {
                readers[index] = pointer => *(byte*)pointer != 0;
                continue;
            }

            if (type.IsValueType)
            {
                readers[index] = pointer => Marshal.PtrToStructure(pointer, type);
                continue;
            }

            var wrap = type.GetMethod("Wrap", BindingFlags.Static | BindingFlags.NonPublic, new[] { typeof(ActorRef) })!;
            readers[index] = pointer => wrap.Invoke(null, new object[] { *(ActorRef*)pointer });
        }

        return readers;
    }

    /// <summary>Binds the engine's API table and fills the host's; returns 1, or 0 on a version mismatch.</summary>
    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    public static int Bind(void* api, void* hostTable)
    {
        // Untyped in the signature: the table is internal, and the engine only passes its address.
        var table = (BehaviourHostTable*)hostTable;

        try
        {
            if (table->Size != (uint)sizeof(BehaviourHostTable) || table->HostVersion != BehaviourHostTable.Version)
            {
                return 0;
            }

            ScriptApi.Bind((ScriptApiTable*)api);
            table->EndSession = &EndSession;
            table->Describe = &Describe;
            table->Create = &Create;
            table->Send = &Send;
            table->Release = &Release;
            table->Tick = &Tick;
            table->ListClasses = &ListClasses;
            table->FreeText = &FreeText;
            table->SetFields = &SetFields;
            table->CaptureFields = &CaptureFields;
            table->ReloadAssemblies = &ReloadAssemblies;
            table->Invoke = &Invoke;

            // Bind runs on the engine thread: awaits in scripts resume there.
            SynchronizationContext.SetSynchronizationContext(new EngineSynchronizationContext());
            return 1;
        }
        catch (Exception exception)
        {
            Console.Error.WriteLine($"Mikoto: the C# behaviour host failed to bind: {exception}");
            return 0;
        }
    }

    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    private static void EndSession(ulong world)
    {
        try
        {
            CoroutineScheduler.EndWorld(world);
            RenderSchedule.EndWorld(world);

            if (!Sessions.Remove(world, out var session))
            {
                return;
            }

            foreach (var (context, _) in session.Assemblies.Values)
            {
                context.Unload();
            }
        }
        catch (Exception exception)
        {
            Report("EndSession", exception);
        }
    }

    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    private static int Describe(ulong world, byte* assembly, byte* className, BehaviourClassAbi* info)
    {
        try
        {
            var behaviourClass = FindClass(world, Text(assembly), Text(className));

            if (behaviourClass == null || !behaviourClass.IsBehaviour)
            {
                return 0;
            }

            info->Messages = behaviourClass.Messages;
            info->ExecutionOrder = behaviourClass.ExecutionOrder;
            info->ExecuteInEditMode = behaviourClass.ExecuteInEditMode ? (byte)1 : (byte)0;
            return 1;
        }
        catch (Exception exception)
        {
            Report(Text(className), exception);
            return 0;
        }
    }

    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    private static nint Create(ulong world, byte* assembly, byte* className, ActorRef* reference, byte* fields)
    {
        var name = Text(className);
        CoroutineScheduler.CurrentWorld = world;

        try
        {
            var behaviourClass = FindClass(world, Text(assembly), name);

            if (behaviourClass == null || !behaviourClass.IsBehaviour)
            {
                return 0;
            }

            // Field initializers and the constructor run here; Awake comes later from the engine.
            var instance = (Behaviour)Activator.CreateInstance(behaviourClass.Type, nonPublic: true)!;
            instance.Reference = *reference;
            var reader = new FieldReader(world);
            ApplyFields(instance, behaviourClass, Text(fields), reader, name);

            if (!ByActor.TryGetValue(reference->Owner, out var list))
            {
                list = new List<Behaviour>();
                ByActor.Add(reference->Owner, list);
            }

            list.Add(instance);
            var record = new BehaviourRecord(instance, behaviourClass) { Pending = reader.Pending.Count > 0 ? reader.Pending : null };
            return GCHandle.ToIntPtr(GCHandle.Alloc(record));
        }
        catch (Exception exception)
        {
            Report(name, exception);
            return 0;
        }
    }

    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    private static void Send(nint handle, uint message, void* argument)
    {
        if (GCHandle.FromIntPtr(handle).Target is not BehaviourRecord record || message >= record.Class.Calls.Length)
        {
            return;
        }

        CoroutineScheduler.CurrentWorld = record.Instance.Reference.World;

        try
        {
            // Every behaviour of the frame exists before the first message ( Awake ).
            if (record.Pending is { } pending)
            {
                record.Pending = null;
                pending.ForEach(resolve => resolve());
            }

            var reader = ArgumentReaders[message];
            var value = argument == null || reader == null ? null : reader((nint)argument);
            record.Class.Calls[message]?.Invoke(record.Instance, value);
        }
        catch (Exception exception)
        {
            Report($"{record.Class.Type.Name}.{BehaviourMessages.Names[message]}", exception);
        }
    }

    /// <summary>Applies saved fields to a running behaviour ( Inspector edits in Play ).</summary>
    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    private static void SetFields(nint handle, byte* fields)
    {
        if (GCHandle.FromIntPtr(handle).Target is not BehaviourRecord record)
        {
            return;
        }

        try
        {
            var reader = new FieldReader(record.Instance.Reference.World);
            ApplyFields(record.Instance, record.Class, Text(fields), reader, record.Class.Type.Name);
            reader.Pending.ForEach(resolve => resolve());
        }
        catch (Exception exception)
        {
            Report(record.Class.Type.Name, exception);
        }
    }

    /// <summary>A running behaviour's fields in the saved form ( hot reload ), freed with FreeText; 0 when it failed.</summary>
    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    private static nint CaptureFields(nint handle)
    {
        if (GCHandle.FromIntPtr(handle).Target is not BehaviourRecord record)
        {
            return 0;
        }

        try
        {
            var buffer = new System.Buffers.ArrayBufferWriter<byte>();

            using (var writer = new Utf8JsonWriter(buffer))
            {
                writer.WriteStartObject();

                foreach (var field in record.Class.OrderedFields)
                {
                    writer.WritePropertyName(field.Info.Name);
                    FieldCodec.Write(writer, field.Info.GetValue(record.Instance), field.Shape);
                }

                writer.WriteEndObject();
            }

            return Marshal.StringToCoTaskMemUTF8(System.Text.Encoding.UTF8.GetString(buffer.WrittenSpan));
        }
        catch (Exception exception)
        {
            Report(record.Class.Type.Name, exception);
            return 0;
        }
    }

    /// <summary>Calls a method by name with a JSON array ( IBehaviourInstance::Invoke ); its result as JSON, or 0.</summary>
    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    private static nint Invoke(nint handle, byte* method, byte* arguments)
    {
        if (GCHandle.FromIntPtr(handle).Target is not BehaviourRecord record)
        {
            return 0;
        }

        var name = Text(method);
        CoroutineScheduler.CurrentWorld = record.Instance.Reference.World;

        try
        {
            if (record.Pending is { } pending)
            {
                record.Pending = null;
                pending.ForEach(resolve => resolve());
            }

            using var document = JsonDocument.Parse(Text(arguments));
            var result = InvokeMethod(record, name, document.RootElement);
            return result == null ? 0 : Marshal.StringToCoTaskMemUTF8(result);
        }
        catch (Exception exception)
        {
            Report($"{record.Class.Type.Name}.{name}", exception);
            return 0;
        }
    }

    private static string? InvokeMethod(BehaviourRecord record, string name, JsonElement arguments)
    {
        const string nothing = "null";

        if (record.Instance is IPredictedBehaviour predicted)
        {
            switch (name)
            {
                case "ReadInput":
                    return predicted.ReadInput();
                case "Simulate":
                    return predicted.Simulate(arguments[0], arguments[1].GetSingle()) ? nothing : null;
            }
        }

        if (record.Class.FindMethod(name) is not { } method)
        {
            return null;
        }

        var parameters = method.GetParameters();
        var values = new object?[parameters.Length];

        for (var index = 0; index < parameters.Length; ++index)
        {
            if (index < arguments.GetArrayLength())
            {
                if (!NetworkCodec.TryRead(arguments[index], parameters[index].ParameterType, record.Instance.Reference.World, out values[index]))
                {
                    return null;
                }
            }
            else if (parameters[index].HasDefaultValue)
            {
                values[index] = parameters[index].DefaultValue;
            }
            else
            {
                return null;
            }
        }

        var result = method.Invoke(record.Instance, values);
        return method.ReturnType == typeof(void) ? nothing : NetworkCodec.Write(result);
    }

    /// <summary>
    /// The script assemblies were rebuilt: the next class lookup of every world loads them again
    /// in a new context. Old contexts unload once their last behaviour is released.
    /// </summary>
    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    private static void ReloadAssemblies()
    {
        try
        {
            foreach (var session in Sessions.Values)
            {
                foreach (var (context, _) in session.Assemblies.Values)
                {
                    context.Unload();
                }

                session.Assemblies.Clear();
                session.Classes.Clear();
                session.Assets.Clear();
            }
        }
        catch (Exception exception)
        {
            Report("ReloadAssemblies", exception);
        }
    }

    /// <summary>Resumes the world's coroutines and awaits due at this point of the frame.</summary>
    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    private static int Tick(ulong world, uint tick)
    {
        CoroutineScheduler.CurrentWorld = world;

        try
        {
            var ran = CoroutineScheduler.Tick(world, (CoroutineTick)tick);

            if ((CoroutineTick)tick == CoroutineTick.EndOfFrame)
            {
                RenderSchedule.Tick(world, Report);
            }

            return ran ? 1 : 0;
        }
        catch (Exception exception)
        {
            Report("Tick", exception);
            return 0;
        }
    }

    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    private static void Release(nint handle)
    {
        var gcHandle = GCHandle.FromIntPtr(handle);

        if (gcHandle.Target is BehaviourRecord destroyed)
        {
            CoroutineScheduler.StopAll(destroyed.Instance);
        }

        if (gcHandle.Target is BehaviourRecord record && ByActor.TryGetValue(record.Instance.Reference.Owner, out var list))
        {
            list.Remove(record.Instance);

            if (list.Count == 0)
            {
                ByActor.Remove(record.Instance.Reference.Owner);
            }
        }

        gcHandle.Free();
    }

    private static BehaviourSession GetSession(ulong world)
    {
        if (!Sessions.TryGetValue(world, out var session))
        {
            session = new BehaviourSession();
            Sessions.Add(world, session);
        }

        return session;
    }

    private static (BehaviourLoadContext Context, Assembly Assembly) LoadAssembly(BehaviourSession session, string assemblyPath)
    {
        if (!session.Assemblies.TryGetValue(assemblyPath, out var loaded))
        {
            var context = new BehaviourLoadContext(assemblyPath);
            loaded = (context, context.LoadScripts(assemblyPath));
            session.Assemblies.Add(assemblyPath, loaded);
        }

        return loaded;
    }

    private static BehaviourClass? FindClass(ulong world, string assemblyPath, string className)
    {
        // Behaviours pass absolute paths, scriptable asset files relative ones: one key for both.
        assemblyPath = Path.GetFullPath(assemblyPath);
        var session = GetSession(world);

        if (session.Classes.TryGetValue((assemblyPath, className), out var cached))
        {
            return cached;
        }

        // Not built yet ( a project's first open ): the build reloads the assemblies, and the
        // classes are described again then.
        if (!File.Exists(assemblyPath))
        {
            return null;
        }

        var loaded = LoadAssembly(session, assemblyPath);
        var type = loaded.Assembly.GetType(className, throwOnError: false);
        BehaviourClass? behaviourClass = null;

        if (type == null || type.IsAbstract || !(type.IsSubclassOf(typeof(Behaviour)) || type.IsSubclassOf(typeof(ScriptableAsset))))
        {
            Debug.LogError($"{className}: no Behaviour or ScriptableAsset class of this name in {Path.GetFileName(assemblyPath)}.");
        }
        else
        {
            behaviourClass = new BehaviourClass(type);
        }

        session.Classes.Add((assemblyPath, className), behaviourClass);
        return behaviourClass;
    }

    // Saved values by field name; a value that no longer fits its field keeps the default.
    private static void ApplyFields(object instance, BehaviourClass behaviourClass, string json, FieldReader reader, string owner)
    {
        if (string.IsNullOrWhiteSpace(json))
        {
            return;
        }

        JsonDocument document;

        try
        {
            document = JsonDocument.Parse(json);
        }
        catch (JsonException)
        {
            Debug.LogWarning($"{owner}: the saved fields are not valid JSON; using the defaults.");
            return;
        }

        using (document)
        {
            foreach (var property in document.RootElement.EnumerateObject())
            {
                if (!behaviourClass.Fields.TryGetValue(property.Name, out var field))
                {
                    continue;
                }

                var info = field.Info;
                var value = FieldCodec.Read(property.Value, field.Shape, info.FieldType, reader, late => info.SetValue(instance, late));

                if (value != null)
                {
                    info.SetValue(instance, value);
                }
            }
        }
    }

    // The file a scriptable asset field or ScriptableAsset.Load names, loaded once per session.
    internal static ScriptableAsset? LoadAsset(ulong world, string path)
    {
        if (string.IsNullOrEmpty(path))
        {
            return null;
        }

        var session = GetSession(world);

        // Saved paths are relative to the project.
        var fullPath = Path.GetFullPath(path, Application.ProjectPath);

        if (session.Assets.TryGetValue(fullPath, out var loaded))
        {
            return loaded;
        }

        // Cached before its fields load, so two assets that reference each other load once.
        session.Assets.Add(fullPath, null);

        try
        {
            using var document = JsonDocument.Parse(File.ReadAllText(fullPath));
            var root = document.RootElement;

            if (Field(root, "Type") != ScriptableAssetFileType || Field(root, "Language") != CSharpLanguageName)
            {
                Debug.LogError($"{path}: not a C# scriptable asset.");
                return null;
            }

            var assetClass = FindAssetClass(world, session, Field(root, "Source"), Field(root, "Class"));

            if (assetClass == null || assetClass.IsBehaviour)
            {
                return null;
            }

            var asset = (ScriptableAsset)Activator.CreateInstance(assetClass.Type, nonPublic: true)!;
            asset.Path = path;
            session.Assets[fullPath] = asset;

            if (root.TryGetProperty("Fields", out var fields))
            {
                // Assets live outside the scene: their component references resolve now.
                var reader = new FieldReader(world);
                ApplyFields(asset, assetClass, fields.GetRawText(), reader, path);
                reader.Pending.ForEach(resolve => resolve());
            }

            asset.Enable();
            return asset;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or JsonException)
        {
            Debug.LogError($"{path}: the scriptable asset could not be read ( {exception.Message} ).");
            return null;
        }
    }

    // An asset names its class's C# project, as behaviours do: its build is the assembly this
    // session already loaded for that project.
    private static BehaviourClass? FindAssetClass(ulong world, BehaviourSession session, string source, string className)
    {
        var project = Path.GetFileNameWithoutExtension(source);

        foreach (var assembly in session.Assemblies.Keys)
        {
            if (Path.GetFileNameWithoutExtension(assembly).Equals(project, StringComparison.OrdinalIgnoreCase))
            {
                return FindClass(world, assembly, className);
            }
        }

        Debug.LogError($"{className}: the C# project {Path.GetFileName(source)} has no build loaded; a behaviour of it must run first.");
        return null;
    }

    private const string ScriptableAssetFileType = "MikotoScriptableAsset";
    private const string CSharpLanguageName = "CSharp";

    private static string Field(JsonElement root, string name) =>
        root.TryGetProperty(name, out var value) && value.ValueKind == JsonValueKind.String ? value.GetString() ?? "" : "";

    // Classes are described for the editor in a session of their own, outside any world; the
    // engine ends it when the assembly changes on disk.
    private const ulong MetadataWorld = ulong.MaxValue;

    /// <summary>The assembly's behaviour and scriptable asset classes as a JSON array ( BehaviourSchema.hh ), or 0.</summary>
    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    private static nint ListClasses(byte* assembly)
    {
        var path = Path.GetFullPath(Text(assembly));

        try
        {
            var loaded = LoadAssembly(GetSession(MetadataWorld), path).Assembly;
            Type?[] types;

            try
            {
                types = loaded.GetTypes();
            }
            catch (ReflectionTypeLoadException exception)
            {
                types = exception.Types;
            }

            var buffer = new System.Buffers.ArrayBufferWriter<byte>();

            using (var writer = new Utf8JsonWriter(buffer))
            {
                writer.WriteStartArray();

                foreach (var type in types)
                {
                    if (type is { IsAbstract: false } && (type.IsSubclassOf(typeof(Behaviour)) || type.IsSubclassOf(typeof(ScriptableAsset))))
                    {
                        BehaviourSchemaWriter.Write(writer, FindClass(MetadataWorld, path, type.FullName ?? type.Name)!);
                    }
                }

                writer.WriteEndArray();
            }

            return Marshal.StringToCoTaskMemUTF8(System.Text.Encoding.UTF8.GetString(buffer.WrittenSpan));
        }
        catch (Exception exception)
        {
            Report(Path.GetFileName(path), exception);
            return 0;
        }
    }

    /// <summary>Frees text the host returned ( ListClasses ).</summary>
    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    private static void FreeText(nint text) => Marshal.FreeCoTaskMem(text);

    private static string Text(byte* utf8) => Marshal.PtrToStringUTF8((nint)utf8) ?? string.Empty;

    private static void Report(string where, Exception exception)
    {
        // A script exception surfaces as the inner exception of a compiled call.
        var cause = exception is TargetInvocationException { InnerException: { } inner } ? inner : exception;

        try
        {
            Debug.LogError($"{where}: {cause}");
        }
        catch (Exception)
        {
            Console.Error.WriteLine($"Mikoto: {where}: {cause}");
        }
    }
}
