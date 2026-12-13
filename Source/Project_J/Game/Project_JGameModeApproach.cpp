#include "Game/Project_JGameMode.h"

#include "Backend/Project_JOnlineWorldSubsystem.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

void AProject_JGameMode::ObserveRegionApproach(const FRegionPlayer& Session, FVector Position, double Now)
{
	static const bool bEnabled = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRegionApproach"));
	if (!bEnabled || !OnlineRegion.IsSet() || RegionGeneration < 0 || IsServerDraining() ||
		!HasOnlineChannelLease() || Session.Epoch <= 0) return;

	// Same 10 Hz observations as the authoritative handover path. Reject a
	// discontinuity. A planned destination, client velocity or camera is not
	// evidence that a player is walking toward the shared edge.
	const FVector Step = Position - Session.LastInside.GetLocation();
	if (Step.ContainsNaN() || Step.SizeSquared2D() < 4. || Step.SizeSquared2D() > FMath::Square(250.)) return;
	const bool bX = FMath::Abs(Step.X) >= FMath::Abs(Step.Y);
	const int32 Direction = (bX ? Step.X : Step.Y) > 0. ? 1 : -1;
	const FVector2D Edge = Direction > 0 ? OnlineRegion->Max : OnlineRegion->Min;
	const double Distance = Direction * (bX ? Edge.X - Position.X : Edge.Y - Position.Y);
	if (Distance < 0. || Distance > FMath::Min(20000., FMath::Abs(bX ? Step.X : Step.Y) * 180.)) return;

	// Bound the entire worker's request rate. A reply never conveys authority.
	// Only a committed, generation-checked heartbeat can admit the territory.
	NextRegionApproach = Now + 4.;
	auto Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("zone"), GetWorld()->GetMapName());
	Body->SetStringField(TEXT("worker"), UProject_JOnlineWorldSubsystem::GuidText(OnlineIncarnation));
	Body->SetNumberField(TEXT("channel"), OnlineChannelId);
	Body->SetStringField(TEXT("generation"), LexToString(RegionGeneration));
	Body->SetStringField(TEXT("character_id"), UProject_JOnlineWorldSubsystem::GuidText(Session.Character));
	Body->SetStringField(TEXT("session_epoch"), LexToString(Session.Epoch));
	Body->SetStringField(TEXT("axis"), bX ? TEXT("x") : TEXT("y"));
	Body->SetNumberField(TEXT("direction"), Direction);
	auto Point = MakeShared<FJsonObject>();
	Point->SetNumberField(TEXT("x"), Position.X);
	Point->SetNumberField(TEXT("y"), Position.Y);
	Point->SetNumberField(TEXT("z"), Position.Z);
	Body->SetObjectField(TEXT("position"), Point);
	UProject_JOnlineWorldSubsystem::Submit(GetWorld(), TEXT("World"), TEXT("Region_Approach"), Body,
		FGuid::NewGuid(), [](const TSharedPtr<FJsonObject>& Reply)
		{
			FString Status;
			if (Reply && Reply->TryGetStringField(TEXT("status"), Status))
				UE_LOG(LogTemp, Verbose, TEXT("Region approach decision %s"), *Status);
		});
}
