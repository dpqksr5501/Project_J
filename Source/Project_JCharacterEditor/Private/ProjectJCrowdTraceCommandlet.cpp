#include "ProjectJCrowdTraceCommandlet.h"
#include "Trace/Analysis.h"
#include "Trace/Analyzer.h"
#include "Trace/DataStream.h"

namespace ProjectJ::CrowdTrace
{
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
