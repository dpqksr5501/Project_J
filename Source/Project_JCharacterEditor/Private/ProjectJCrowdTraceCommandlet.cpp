#include "ProjectJCrowdTraceCommandlet.h"
#include "Trace/Analysis.h"
#include "Trace/Analyzer.h"
#include "Trace/DataStream.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace ProjectJ::CrowdTrace
{
// Frame channel only. Never infer frame durations from task events or wall
// clock gaps. Incomplete first/last frames remain outside all percentiles.
class FFrameEvents final : public UE::Trace::IAnalyzer
{
	enum : uint16 { Begin, End, BeginGame, EndGame, BeginRender, EndRender };
	struct FLane
	{
		uint64 LastCycle = 0;
		TOptional<double> Open;
		TArray<double> Ms;
		int32 Unpaired = 0;
	};
	FLane Lanes[2];

public:
	void OnAnalysisBegin(const FOnAnalysisContext& Context) override
	{
		auto& B = Context.InterfaceBuilder;
		B.RouteEvent(Begin, "Misc", "BeginFrame");
		B.RouteEvent(End, "Misc", "EndFrame");
		B.RouteEvent(BeginGame, "Misc", "BeginGameFrame");
		B.RouteEvent(EndGame, "Misc", "EndGameFrame");
		B.RouteEvent(BeginRender, "Misc", "BeginRenderFrame");
		B.RouteEvent(EndRender, "Misc", "EndRenderFrame");
	}

	bool OnEvent(uint16 Route, EStyle, const FOnEventContext& Context) override
	{
		const auto& Data = Context.EventData;
		const uint8 Type = Route <= End ? Data.GetValue<uint8>("FrameType") : uint8(Route >= BeginRender);
		if (Type >= UE_ARRAY_COUNT(Lanes)) return true;
		FLane& Lane = Lanes[Type];
		uint64 Cycle = 0;
		if (Route <= End)
		{
			Cycle = Data.GetValue<uint64>("Cycle");
		}
		else
		{
			// Legacy Misc game/render markers encode a per-lane 7-bit delta.
			const uint8* Bytes = Data.GetAttachment();
			const uint32 Size = Data.GetAttachmentSize();
			uint32 I = 0;
			for (; I < Size && I < 10; ++I)
			{
				Cycle |= uint64(Bytes[I] & 127) << (I * 7);
				if (!(Bytes[I] & 128)) break;
			}
			if (I == Size || I == 10) { ++Lane.Unpaired; Lane.Open.Reset(); return true; }
			Lane.LastCycle += Cycle;
			Cycle = Lane.LastCycle;
		}
		const double Time = Context.EventTime.AsSeconds(Cycle);
		if (Route == Begin || Route == BeginGame || Route == BeginRender)
		{
			if (Lane.Open.IsSet()) ++Lane.Unpaired;
			Lane.Open = Time;
		}
		else
		{
			if (Lane.Open.IsSet() && FMath::IsFinite(Time) && Time >= Lane.Open.GetValue())
				Lane.Ms.Add((Time - Lane.Open.GetValue()) * 1000.);
			else ++Lane.Unpaired;
			Lane.Open.Reset();
		}
		return true;
	}

	void Append(FString& Text, int32 Index, bool bRead)
	{
		for (int32 Type = 0; Type < 2; ++Type)
		{
			FLane& Lane = Lanes[Type];
			Lane.Ms.Sort();
			const int32 N = Lane.Ms.Num();
			Text.Appendf(TEXT("%d,%s,%d,%d,%d,"), Index, Type ? TEXT("Render") : TEXT("Game"),
				int32(bRead), Lane.Unpaired + int32(Lane.Open.IsSet()), N);
			if (!N) { Text += TEXT(",,,,,\n"); continue; }
			double Sum = 0.;
			for (const double Value : Lane.Ms) Sum += Value;
			const auto Percentile = [&](int32 P) { return Lane.Ms[(int64(N) * P + 99) / 100 - 1]; };
			Text.Appendf(TEXT("%.9f,%.9f,%.9f,%.9f,%.9f,%.9f\n"),
				Sum / N, Lane.Ms[0], Lane.Ms.Last(), Percentile(50), Percentile(95), Percentile(99));
		}
	}
};

static int32 ExportFrames(const FString& List)
{
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
	TArray<FString> Paths;
	if (!FPaths::IsUnderDirectory(List, Root) || !FFileHelper::LoadFileToStringArray(Paths, *List) || !Paths.Num()) return 5;
	TUniquePtr<FArchive> Out(IFileManager::Get().CreateFileWriter(*(List + TEXT(".frames.csv")), FILEWRITE_NoReplaceExisting));
	if (!Out) return 6;
	FString Text = TEXT("Index,Lane,Opened,Unpaired,Samples,MeanMs,MinimumMs,MaximumMs,P50Ms,P95Ms,P99Ms\n");
	for (int32 I = 0; I < Paths.Num(); ++I)
	{
		const FString Path = FPaths::ConvertRelativePathToFull(Paths[I]);
		if (!FPaths::IsUnderDirectory(Path, Root) || !Path.EndsWith(TEXT(".utrace"))) return 7;
		FFrameEvents Frames;
		UE::Trace::FFileDataStream Input;
		const bool bRead = Input.Open(*Path);
		if (bRead)
		{
			UE::Trace::FAnalysisContext Analysis;
			Analysis.AddAnalyzer(Frames);
			auto Processor = Analysis.Process(Input);
			Processor.Wait();
		}
		Frames.Append(Text, I, bRead);
		FTCHARToUTF8 Bytes(*Text);
		Out->Serialize(const_cast<ANSICHAR*>(Bytes.Get()), Bytes.Length());
		Out->Flush();
		if (Out->IsError()) return 8;
		Text.Reset();
	}
	return Out->Close() ? 0 : 9;
}

class FTaskEvents final : public UE::Trace::IAnalyzer
{
	enum : uint16 { Launch, Schedule, Start, Finish, Complete, Edge, Wait, Resume, Mark, Evaluate };
	FArchive& File;
	FString Buffer;

	void Flush()
	{
		FTCHARToUTF8 Data(*Buffer);
		File.Serialize(const_cast<ANSICHAR*>(Data.Get()), Data.Length());
		Buffer.Reset();
	}

public:
	int32 Markers = 0, Edges = 0, Waits = 0;
	explicit FTaskEvents(FArchive& InFile) : File(InFile) {}
	void OnAnalysisBegin(const FOnAnalysisContext& Context) override
	{
		auto& B = Context.InterfaceBuilder;
		B.RouteEvent(Launch, "TaskTrace", "Launched");
		B.RouteEvent(Schedule, "TaskTrace", "Scheduled");
		B.RouteEvent(Start, "TaskTrace", "Started");
		B.RouteEvent(Finish, "TaskTrace", "Finished");
		B.RouteEvent(Complete, "TaskTrace", "Completed");
		B.RouteEvent(Edge, "TaskTrace", "SubsequentAdded");
		B.RouteEvent(Wait, "TaskTrace", "WaitingStarted");
		B.RouteEvent(Resume, "TaskTrace", "WaitingFinished");
		B.RouteEvent(Mark, "ProjectJCrowd", "Completion");
		B.RouteEvent(Evaluate, "ProjectJCrowd", "Evaluation");
		Buffer = TEXT("event\ttime_s\tthread\tpayload\n");
	}

	bool OnEvent(uint16 Route, EStyle, const FOnEventContext& Context) override
	{
		const auto& Data = Context.EventData;
		const double Time = Context.EventTime.AsSeconds(Data.GetValue<uint64>("Timestamp"));
		// L launch, Q ready, S start, F finish, C complete, E edge, W wait, R resume, M mesh.
		Buffer.Appendf(TEXT("%c\t%.9f\t%u"), TEXT("LQSFCEWRMV")[Route], Time, Context.ThreadInfo.GetId());
		if (Route <= Edge) Buffer.Appendf(TEXT("\t%llu"), Data.GetValue<uint64>("TaskId"));
		if (Route == Launch)
		{
			FString Name;
			Data.GetString("DebugName", Name);
			Name.ReplaceCharInline('\t', ' ');
			Name.ReplaceCharInline('\n', ' ');
			Name.ReplaceCharInline('\r', ' ');
			Buffer.Appendf(TEXT("\t%s"), *Name);
		}
		else if (Route == Edge)
		{
			++Edges;
			Buffer.Appendf(TEXT("\t%llu"), Data.GetValue<uint64>("SubsequentId"));
		}
		else if (Route == Wait)
		{
			++Waits;
			for (uint64 Id : Data.GetArrayView<uint64>("Tasks")) Buffer.Appendf(TEXT("\t%llu"), Id);
		}
		else if (Route == Evaluate)
		{
			Buffer.Appendf(TEXT("\t%u"), Data.GetValue<uint32>("Mesh"));
		}
		else if (Route == Mark)
		{
			++Markers;
			Buffer.Appendf(TEXT("\t%llu\t%u\t%u"), Data.GetValue<uint64>("Frame"), Data.GetValue<uint32>("Mesh"),
				uint32(Data.GetValue<uint8>("Role")));
		}
		Buffer.AppendChar('\n');
		if (Buffer.Len() >= 262144) Flush();
		return !File.IsError();
	}
	void OnAnalysisEnd() override { Flush(); }
};
}

int32 UProjectJCrowdTraceCommandlet::Main(const FString& Params)
{
	FString Run;
	if (FParse::Value(*Params, TEXT("FrameList="), Run))
		return ProjectJ::CrowdTrace::ExportFrames(FPaths::ConvertRelativePathToFull(Run));
	if (!FParse::Value(*Params, TEXT("RunRoot="), Run)) return 1;
	UE::Trace::FFileDataStream Input;
	if (!Input.Open(*(Run / TEXT("Client1.utrace")))) return 2;
	TUniquePtr<FArchive> Out(IFileManager::Get().CreateFileWriter(*(Run / TEXT("CombatTasks.tsv")), FILEWRITE_NoReplaceExisting));
	if (!Out) return 3;
	ProjectJ::CrowdTrace::FTaskEvents Events(*Out);
	UE::Trace::FAnalysisContext Analysis;
	Analysis.AddAnalyzer(Events);
	auto Processor = Analysis.Process(Input);
	Processor.Wait();
	UE_LOG(LogTemp, Display, TEXT("COMBAT_TASK_EXPORT markers=%d edges=%d waits=%d"), Events.Markers, Events.Edges, Events.Waits);
	return Out->Close() && Events.Markers && Events.Edges && Events.Waits ? 0 : 4;
}
