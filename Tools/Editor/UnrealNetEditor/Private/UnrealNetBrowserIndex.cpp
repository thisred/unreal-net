#include "UnrealNetBrowser.h"

#include "Dom/JsonObject.h"
#include "Internationalization/Regex.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealNetReflection.h"

namespace UnrealNetBrowser
{
namespace
{
TArray<FDiagnostic> Problems;

// Indexes and compiler output can contain generated paths and #line directives.
// Only offer navigation to C# source files in this project.
FString Source(const FString& Path)
{
    if (!Path.EndsWith(TEXT(".cs")) || Path.Contains(TEXT("\"")))
        return {};
    const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    const FString Resolved = FPaths::ConvertRelativePathToFull(Root, Path);
    if (!FPaths::IsUnderDirectory(Resolved, Root) || !FPaths::FileExists(Resolved))
        return {};
    return Resolved;
}
} // namespace

bool FIndex::Load()
{
    Types.Reset();
    FString Contents;
    TSharedPtr<FJsonObject> Root;
    const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
    if (!FFileHelper::LoadFileToString(Contents, *(FUnrealNetReflection::ManagedRoot() / TEXT("EditorIndex.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Contents), Root) || !Root ||
        !Root->TryGetArrayField(TEXT("types"), Items))
        return false;
    TMap<FString, TSharedPtr<FType>> Parsed;
    for (const auto& Item : *Items)
    {
        const TSharedPtr<FJsonObject>* Object = nullptr;
        auto Type = MakeShared<FType>();
        FString File;
        if (!Item || !Item->TryGetObject(Object) || !Object || !Object->IsValid() ||
            !(*Object)->TryGetStringField(TEXT("name"), Type->Name) || Type->Name.IsEmpty() ||
            Parsed.Contains(Type->Name) || !(*Object)->TryGetStringField(TEXT("kind"), Type->Kind) ||
            !(*Object)->TryGetStringField(TEXT("file"), File) ||
            !(*Object)->TryGetNumberField(TEXT("line"), Type->Location.Line) ||
            !(*Object)->TryGetStringArrayField(TEXT("dependencies"), Type->Dependencies))
            return false;
        if (Type->Location.Line > 0)
            Type->Location.File = Source(File);
        Parsed.Add(Type->Name, Type);
    }
    Parsed.KeySort([](const FString& A, const FString& B) { return A < B; });
    for (auto& Pair : Parsed)
        for (const auto& Target : Pair.Value->Dependencies)
            if (const auto* Found = Parsed.Find(Target))
                (*Found)->ReferencedBy.AddUnique(Pair.Key);
    Types = MoveTemp(Parsed);
    return true;
}

TArray<FString> FIndex::Affected(const FString& Name) const
{
    TSet<FString> Seen;
    TArray<FString> Queue;
    Seen.Add(Name);
    Queue.Add(Name);
    for (int32 I = 0; I < Queue.Num(); ++I)
    {
        if (const auto* Found = Types.Find(Queue[I]))
        {
            for (const FString& Ref : (*Found)->ReferencedBy)
            {
                if (!Seen.Contains(Ref))
                {
                    Seen.Add(Ref);
                    Queue.Add(Ref);
                }
            }
        }
    }
    Queue.RemoveAt(0);
    return Queue;
}

const TArray<FDiagnostic>& Diagnostics()
{
    return Problems;
}

void Report(const FString& Output)
{
    Problems.Reset();
    if (!Output.IsEmpty())
    {
        TArray<FString> Lines;
        Output.ParseIntoArrayLines(Lines);
        // Match MSBuild locations independently of the output language.
        const FRegexPattern Pattern(TEXT(R"(((?:[A-Za-z]:[\\/]|Managed[\\/]).+?\.cs)\((\d+),(\d+)(?:,\d+,\d+)?\)\s*:\s*(.+))"));
        TSet<FString> Seen;
        for (const FString& Line : Lines)
        {
            FRegexMatcher Match(Pattern, Line);
            if (!Match.FindNext())
                continue;
            FLocation Location{Source(Match.GetCaptureGroup(1)), FCString::Atoi(*Match.GetCaptureGroup(2)),
                               FCString::Atoi(*Match.GetCaptureGroup(3))};
            if (Location.Line < 1 || Location.Column < 1 || Location.File.IsEmpty())
                continue;
            const FString Key = Match.GetCaptureGroup(0);
            if (Seen.Contains(Key))
                continue;
            Seen.Add(Key);
            Problems.Add({MoveTemp(Location), Match.GetCaptureGroup(4)});
            if (Problems.Num() >= 100)
                break;
        }
    }
    Refresh();
}
} // namespace UnrealNetBrowser
