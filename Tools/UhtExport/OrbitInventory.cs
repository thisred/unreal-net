using EpicGames.Core;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace Orbit.Tools;

public static partial class OrbitExport
{
    private sealed record Declaration(string Module, string Owner, string Name, string Kind, string Signature, string Reason,
        string? RuntimeExclusion = null);

    // Diagnostics must not expand the emitted type graph or change the ABI digest.
    private static object Inventory(UhtSession session, UhtClass component, Component[] components)
    {
        var catalog = new ReferenceCatalog(session, component, components);
        var library = FindClass(session, "Engine", "UBlueprintFunctionLibrary");
        var entries = new List<Declaration>();
        foreach (var module in session.Modules.Where(IsRuntimeModule))
        {
            foreach (var file in module.Headers)
            {
                string? header = file.HeaderFileType is not (UhtHeaderFileType.Public or UhtHeaderFileType.Classes)
                    ? "非公开头文件" : (module.ScriptPackage.PackageFlags &
                        (EPackageFlags.EditorOnly | EPackageFlags.Developer | EPackageFlags.UncookedOnly)) != 0
                        ? "编辑器或开发模块" : null;
                foreach (var type in file.Children)
                {
                    var kind = type switch { UhtClass => "class", UhtScriptStruct => "struct", UhtEnum => "enum", _ => null };
                    if (kind == null) continue;
                    string? blocked = header ?? Exclusion(type);
                    if (type is UhtClass owner)
                    {
                        if (owner.ClassType != UhtClassType.Class) blocked ??= "接口声明";
                        if (blocked == null && !catalog.RuntimeClass(owner)) blocked = "类型或父类不可用于运行时";
                        // Do not use catalog, proxy eligibility or mapping success to select the denominator.
                        string? ownerExclusion = header ?? RuntimeRestriction(owner);
                        bool isComponent = owner.IsChildOf(component);
                        if (isComponent && blocked == null && catalog.Reference(owner) == null)
                            blocked = "组件或其父类未进入自动映射";
                        foreach (var child in owner.Children)
                        {
                            if (child is not (UhtFunction or UhtProperty)) continue;
                            string category = child switch
                            {
                                UhtFunction => "method", UhtMulticastDelegateProperty => "event", _ => "property"
                            };
                            string signature = child is UhtFunction function
                                ? (function.ReturnProperty is {} result ? TypeName(result) : "void") + " " + child.SourceName +
                                  "(" + string.Join(", ", function.ParameterProperties.ToArray().Cast<UhtProperty>()
                                      .Select(p => TypeName(p) + " " + p.SourceName)) + ")"
                                : TypeName((UhtProperty)child) + " " + child.SourceName;
                            string reason = blocked ?? Exclusion(child) ?? (child is UhtFunction call
                                ? FunctionIssue(call, owner.IsChildOf(library), isComponent, catalog)
                                : FieldIssue((UhtProperty)child, isComponent, catalog));
                            entries.Add(new(module.ShortName, owner.SourceName, child.SourceName, category, signature, reason,
                                ownerExclusion ?? RuntimeRestriction(child)));
                        }
                        blocked ??= owner.IsChildOf(component) ? "组件不符合运行时创建或代理条件" : "无可导出成员或基类";
                    }
                    else if (blocked == null)
                    {
                        blocked = catalog.Value(type) != null ? "未被已导出的签名引用" : ValueIssue(type, catalog);
                    }
                    entries.Add(new(module.ShortName, type.SourceName, type.EngineName, kind, kind + " " + type.SourceName, blocked));
                }
            }
        }
        return new
        {
            entries = entries.OrderBy(r => r.Module, StringComparer.Ordinal).ThenBy(r => r.Owner, StringComparer.Ordinal)
                .ThenBy(r => r.Kind, StringComparer.Ordinal).ThenBy(r => r.Name, StringComparer.Ordinal).ThenBy(r => r.Signature, StringComparer.Ordinal),
            excludedModules = session.Modules.Where(m => !IsRuntimeModule(m)).OrderBy(m => m.ShortName, StringComparer.Ordinal)
                .Select(m => new { name = m.ShortName, reason = m.ShortName == "OrbitBridge" ? "绑定插件自身" : m.Module.ModuleType.ToString() })
        };
    }

    private static string? RuntimeRestriction(UhtType type)
    {
        if (type is UhtClass owner)
        {
            if (owner.ClassType != UhtClassType.Class) return "接口声明";
            if (owner.ClassFlags.HasFlag(EClassFlags.Deprecated) || owner.MetaData.ContainsKey("DeprecatedNode"))
                return "已废弃";
        }
        if (type is UhtFunction function)
        {
            var flags = function.FunctionFlags;
            if (flags.HasFlag(EFunctionFlags.Delegate)) return "委托签名";
            if (flags.HasFlag(EFunctionFlags.EditorOnly)) return "编辑器函数";
            if (!flags.HasFlag(EFunctionFlags.Public)) return "非公开方法";
        }
        if (type is UhtProperty field)
        {
            if (field.PropertyCategory != UhtPropertyCategory.Member) return "非成员字段";
            if (field.PropertyFlags.HasFlag(EPropertyFlags.EditorOnly)) return "编辑器字段";
            if (!field.PropertyFlags.HasFlag(EPropertyFlags.NativeAccessSpecifierPublic) ||
                !field.PropertyExportFlags.HasFlag(UhtPropertyExportFlags.Public)) return "非公开字段";
        }
        if (type.MetaData.ContainsKey("DevelopmentOnly")) return "仅开发构建";
        return LifetimeRestriction(type) ?? (HasProxyAnnotation(type, deprecatedOnly: true) ? "已废弃" : null);
    }

    private static string? LifetimeRestriction(UhtType type)
    {
        if (type.DefineScope != UhtDefineScope.None) return "条件编译 · " + type.DefineScope;
        if (type.Deprecated || type.SourceName.EndsWith("_DEPRECATED", StringComparison.OrdinalIgnoreCase) ||
            type.MetaData.ContainsKey("DeprecatedProperty") || type.MetaData.ContainsKey("DeprecatedFunction") ||
            type.MetaData.ContainsKey("DeprecationMessage") ||
            type.MetaData.GetValueOrDefault("DisplayName").Contains("(Deprecated)", StringComparison.OrdinalIgnoreCase))
            return "已废弃";
        return null;
    }

    private static string? Exclusion(UhtType type)
    {
        if (LifetimeRestriction(type) is { } why) return why;
        if (!ProxyIdentifier(type.SourceName) || !ProxyIdentifier(type.EngineName)) return "标识符不能导出";
        if (type is UhtFunction or UhtProperty && type.SourceName != type.EngineName) return "反射名称不同";
        if (type is UhtClass { ClassType: not UhtClassType.Class }) return "接口声明";
        foreach (string key in new[] { "BlueprintPrivate", "BlueprintProtected", "BlueprintInternalUseOnly", "DevelopmentOnly", "CallInEditor" })
            if (type.MetaData.ContainsKey(key)) return "元数据限制 · " + key;
        if (type.MetaData.GetValueOrDefault("Category").Split('|')[0].Equals("Editor", StringComparison.OrdinalIgnoreCase))
            return "编辑器分类";
        return null;
    }

    private static string ValueIssue(UhtType type, ReferenceCatalog catalog)
    {
        if (type is UhtEnum e)
        {
            if (!e.EnumFlags.HasFlag(EEnumFlags.Flags) && e.MetaData.ContainsKey("Bitflags")) return "仅编辑器位掩码元数据";
            if (e.EnumValues.Any(v => v.Value is < 0 or > int.MaxValue)) return "负值、未解析或超出范围的枚举";
            return "缺少可公开的枚举值或声明受限";
        }
        if (type is UhtScriptStruct s && s.SuperScriptStruct != null) return "原生父结构体或派生字段受限";
        if (!type.MetaData.ContainsKey("BlueprintType")) return "未声明 BlueprintType";
        foreach (var field in type.Children.OfType<UhtProperty>())
        {
            if (field.PropertyExportFlags != UhtPropertyExportFlags.Public || field.Setter != null || field.Getter != null)
                return "结构体字段访问限制 · " + field.SourceName;
            if (NativeType(field, catalog, true) == null) return "结构体字段类型 · " + TypeName(field) + " " + field.SourceName;
        }
        return "特殊结构体布局、字段数量或名称受限";
    }

    private static string FieldIssue(UhtProperty field, bool component, ReferenceCatalog catalog)
    {
        if (!field.PropertyExportFlags.HasFlag(UhtPropertyExportFlags.Public) ||
            !field.PropertyFlags.HasFlag(EPropertyFlags.NativeAccessSpecifierPublic)) return "非公开字段";
        if (field.PropertyExportFlags != UhtPropertyExportFlags.Public)
            return "字段附加导出标志 · " + (field.PropertyExportFlags & ~UhtPropertyExportFlags.Public);
        if (HasProxyAnnotation(field)) return "已废弃或实验性字段";
        if (field.PropertyCategory != UhtPropertyCategory.Member) return "非成员字段";
        if (field.ArrayDimensions != null) return "固定长度数组";
        if (field is UhtMulticastDelegateProperty)
            return !field.PropertyFlags.HasFlag(EPropertyFlags.BlueprintAssignable) ? "事件未公开订阅" :
                field.PropertyFlags.HasFlag(EPropertyFlags.BlueprintAuthorityOnly) ? "限权威端订阅" : "事件声明类无代理";
        if (!field.PropertyFlags.HasFlag(EPropertyFlags.BlueprintVisible)) return "字段未对蓝图公开";
        if (field.Getter != null || field.Setter != null || field.MetaData.ContainsKey("FieldNotify") ||
            field.MetaData.ContainsKey("BlueprintGetter") || field.MetaData.ContainsKey("BlueprintSetter"))
            return "字段访问器或通知";
        if (component)
        {
            if ((field.PropertyFlags & (EPropertyFlags.Net | EPropertyFlags.RepNotify)) != 0) return "组件复制字段";
            if (field is not (UhtBoolProperty or UhtIntProperty or UhtFloatProperty or UhtDoubleProperty))
                return "组件直接访问仅支持标量 · " + TypeName(field);
            if (HasDeprecatedDeclaration(field)) return "已废弃的组件字段";
            return "组件字段范围或名称受限";
        }
        if (NativeType(field, catalog) == null) return "缺少字段转换 · " + TypeName(field);
        return "字段未通过代理筛选 · " + field.SourceName;
    }

    private static string FunctionIssue(UhtFunction function, bool library, bool component, ReferenceCatalog catalog)
    {
        var flags = function.FunctionFlags;
        if (flags.HasFlag(EFunctionFlags.EditorOnly)) return "编辑器函数";
        if (flags.HasFlag(EFunctionFlags.Delegate)) return "委托签名";
        if (!flags.HasFlag(EFunctionFlags.Public)) return "非公开方法";
        if (flags.HasFlag(EFunctionFlags.Net)) return "网络函数";
        if (flags.HasFlag(EFunctionFlags.BlueprintAuthorityOnly)) return "限权威端调用";
        if (!flags.HasFlag(EFunctionFlags.Native)) return "无原生实现";
        if (!flags.HasFlag(EFunctionFlags.BlueprintCallable)) return "方法未对蓝图公开";
        if (function.MetaData.ContainsKey("Latent") || function.MetaData.ContainsKey("LatentInfo")) return "Latent 异步方法";
        if (flags.HasFlag(EFunctionFlags.Static) != library) return "非函数库静态入口";
        if (function.FunctionExportFlags.HasFlag(UhtFunctionExportFlags.CustomThunk)) return "自定义 thunk";
        foreach (string key in new[] { "CustomStructureParam", "ArrayParm", "MapParam", "SetParam" })
            if (function.MetaData.ContainsKey(key)) return "泛型引脚 · " + key;
        if (function.ReturnProperty is { } value &&
            (value.PropertyFlags & (EPropertyFlags.ReferenceParm | EPropertyFlags.ConstParm)) != 0)
            return "引用或 const 返回值 · " + TypeName(value);
        if (function.ParameterProperties.Length > 16) return "超过 16 个参数";
        if (function.ReturnProperty is { } result && NativeType(result, catalog) == null) return "缺少返回转换 · " + TypeName(result);
        foreach (UhtProperty arg in function.ParameterProperties.Span)
        {
            if (!ProxyIdentifier(arg.SourceName) || arg.SourceName.StartsWith("__orbit", StringComparison.Ordinal))
                return "参数标识符受限 · " + arg.SourceName;
            if (!arg.PropertyFlags.HasFlag(EPropertyFlags.ConstParm) &&
                (arg.PropertyFlags.HasFlag(EPropertyFlags.ReferenceParm) && !arg.PropertyFlags.HasFlag(EPropertyFlags.OutParm) ||
                 arg is UhtDelegateProperty && arg.PropertyFlags.HasFlag(EPropertyFlags.OutParm)))
                return "不支持的参数方向 · " + arg.SourceName;
            if (arg is not UhtDelegateProperty && NativeType(arg, catalog) == null)
                return "缺少参数转换 · " + TypeName(arg) + " " + arg.SourceName;
        }
        if (function.MetaData.ContainsKey("WorldContext")) return "无法自动绑定 WorldContext";
        if (HasProxyAnnotation(function)) return "原生声明注解限制";
        if (component) return "组件方法无直接调用入口";
        return "方法未通过代理筛选 · " + function.SourceName;
    }
}
