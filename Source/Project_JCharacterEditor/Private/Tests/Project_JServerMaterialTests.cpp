#if WITH_DEV_AUTOMATION_TESTS
#include "Materials/Material.h"
#include "Materials/MaterialExpression.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "UObject/LinkerLoad.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJServerMaterialExports, "ProjectJ.Warnings.ServerMaterialExports",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProjectJServerMaterialExports::RunTest(const FString&)
{
    // Compare the uncooked server's diagnostic with the same package under
    // the editor's full export view. Never resave or repair a material here.
    TMap<FString, int32> Materials;
    FString ServerLog;
    if (FParse::Value(FCommandLine::Get(), TEXT("ProjectJMaterialServerLog="), ServerLog))
    {
        TArray<FString> Lines;
        if (!FFileHelper::LoadFileToStringArray(Lines, *ServerLog))
        {
            AddError(TEXT("Cannot read the requested dedicated server log"));
            return false;
        }
        const FString Prefix(TEXT("LogMaterial: Warning: Material /"));
        for (const FString& Line : Lines)
        {
            const int32 Start = Line.Find(Prefix);
            if (Start == INDEX_NONE) continue;
            FString Path, Tail;
            if (!Line.Mid(Start + Prefix.Len() - 1).Split(TEXT(" dropped "), &Path, &Tail)) continue;
            const int32 Count = FCString::Atoi(*Tail);
            if (Count <= 0 || !FPackageName::IsValidObjectPath(Path) ||
                (Materials.Contains(Path) && Materials[Path] != Count))
            {
                AddError(TEXT("Invalid or inconsistent server material diagnostic"));
                return false;
            }
            Materials.Add(Path, Count);
        }
        if (!TestFalse(TEXT("Expected at least one dropped material diagnostic"), Materials.IsEmpty())) return false;
    }
    else
    {
        Materials.Add(TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial"), INDEX_NONE);
    }

    int32 Total = 0;
    for (const auto& Entry : Materials)
    {
        UMaterial* Material = LoadObject<UMaterial>(nullptr, *Entry.Key);
        if (!TestNotNull(*Entry.Key, Material)) return false;
        int32 Filtered = 0;
        for (const UMaterialExpression* Expression : Material->GetExpressions())
        {
            if (!TestNotNull(*Entry.Key, Expression)) return false;
            const FLinkerLoad* Linker = Expression->GetLinker();
            if (!Linker || !Linker->ExportMap.IsValidIndex(Expression->GetLinkerIndex())) continue;
            const FObjectExport& Export = Linker->ExportMap[Expression->GetLinkerIndex()];
            if (Export.Object == Expression && Export.bNotForServer && Export.bNotAlwaysLoadedForEditorGame &&
                !Export.bExportLoadFailed && Export.OuterIndex.IsExport() && Linker->Exp(Export.OuterIndex).Object == Material)
                ++Filtered;
        }
        if (Entry.Value == INDEX_NONE) TestTrue(TEXT("Engine material has client-only expressions"), Filtered > 0);
        else TestEqual(*Entry.Key, Filtered, Entry.Value);
        Total += Filtered;
    }
    AddInfo(FString::Printf(TEXT("Materials=%d verified client-only expressions=%d"), Materials.Num(), Total));
    return !HasAnyErrors();
}
#endif
