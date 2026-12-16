#include "Backend/Project_JGatewaySubsystem.h"
#include "Backend/Project_JGatewayResponseBuffer.h"
#include "HttpModule.h"
#include "HttpManager.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "TimerManager.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "HAL/PlatformMisc.h"
#include "Dom/JsonObject.h"
#include "JsonObjectConverter.h"
#include "Misc/Base64.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Serialization/JsonSerializer.h"
#include "MMO/Coordination.h"

namespace
{
FProject_JBackendRequestContext NormalizeRequestContext(FProject_JBackendRequestContext RequestContext)
{
	if (!RequestContext.HasRequestId())
	{
		RequestContext.RequestId = FProject_JRequestId::NewId();
	}
	return RequestContext;
}

EProject_JBackendFailureKind ClassifyFailure(int32 StatusCode, bool bConnectedSuccessfully, bool bDispatchFailed)
{
	if (bDispatchFailed)
	{
		return EProject_JBackendFailureKind::DispatchFailed;
	}
	if (!bConnectedSuccessfully || StatusCode <= 0)
	{
		return EProject_JBackendFailureKind::ConnectionFailed;
	}
	if (StatusCode == 429)
	{
		return EProject_JBackendFailureKind::RateLimited;
	}
	if (StatusCode >= 500)
	{
		return EProject_JBackendFailureKind::ServerError;
	}
	if (StatusCode >= 400)
	{
		return EProject_JBackendFailureKind::ClientError;
	}
	return EProject_JBackendFailureKind::Unknown;
}

bool IsRetryableBackendFailure(EProject_JBackendFailureKind FailureKind, int32 StatusCode)
{
	return
		FailureKind == EProject_JBackendFailureKind::ConnectionFailed ||
		FailureKind == EProject_JBackendFailureKind::RateLimited ||
		FailureKind == EProject_JBackendFailureKind::ServerError ||
		StatusCode == 408;
}

FProject_JBackendResponseEnvelope BuildResponseEnvelope(
	const FProject_JBackendRequestContext& RequestContext,
	FHttpResponsePtr ResponsePtr,
	bool bConnectedSuccessfully,
	bool bDispatchFailed)
{
	FProject_JBackendResponseEnvelope Envelope;
	Envelope.RequestContext = RequestContext;
	Envelope.HttpStatusCode = ResponsePtr.IsValid() ? ResponsePtr->GetResponseCode() : 0;
	// The bounded stream is the sole owner of response bytes.
	if (!ResponsePtr.IsValid()) Envelope.ResponseData = TEXT("Connection Failed");
	Envelope.bSucceeded = !bDispatchFailed && bConnectedSuccessfully && ResponsePtr.IsValid() && EHttpResponseCodes::IsOk(Envelope.HttpStatusCode);
	Envelope.FailureKind = Envelope.bSucceeded
		? EProject_JBackendFailureKind::None
		: ClassifyFailure(Envelope.HttpStatusCode, bConnectedSuccessfully, bDispatchFailed);
	Envelope.bRetryable = !Envelope.bSucceeded && IsRetryableBackendFailure(Envelope.FailureKind, Envelope.HttpStatusCode);
	ApplyProjectJBackendOutcomePolicy(Envelope, !bDispatchFailed);
	return Envelope;
}

bool IsGatewayRouteValid(const FString& Route)
{
	if (Route.IsEmpty() || Route.Len() > 512 || Route.StartsWith(TEXT("//"))) return false;
	for (TCHAR Ch : Route)
		if (!((Ch >= 'a' && Ch <= 'z') || (Ch >= 'A' && Ch <= 'Z') || (Ch >= '0' && Ch <= '9') ||
			Ch == '/' || Ch == '_' || Ch == '-' || Ch == '.')) return false;
	TArray<FString> Segments;
	Route.ParseIntoArray(Segments, TEXT("/"));
	return !Segments.Contains(TEXT("..")) && !Segments.Contains(TEXT("."));
}

FString JoinGatewayUrl(const FString& BaseUrl, const FString& Endpoint)
{
	const bool bBaseEndsSlash = BaseUrl.EndsWith(TEXT("/"));
	const bool bEndpointStartsSlash = Endpoint.StartsWith(TEXT("/"));
	if (bBaseEndsSlash && bEndpointStartsSlash)
	{
		return BaseUrl + Endpoint.Mid(1);
	}
	if (!bBaseEndsSlash && !bEndpointStartsSlash)
	{
		return BaseUrl + TEXT("/") + Endpoint;
	}
	return BaseUrl + Endpoint;
}

TSharedPtr<IHttpRequest, ESPMode::ThreadSafe> CreateGatewayRequest(
	const FString& GatewayUrl,
	const FString& Endpoint,
	const FString& Payload,
	const FProject_JBackendRequestContext& RequestContext,
	int32 MaxResponseBytes,
	TFunction<void(const FProject_JBackendResponseEnvelope&)> OnEnvelope,
	const FString& RuntimeAuthorization)
{
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	FString Url = JoinGatewayUrl(GatewayUrl, Endpoint);
	if (!RuntimeAuthorization.IsEmpty())
	{
		Url += TEXT("?unwrap");
		Request->SetHeader(TEXT("Authorization"), RuntimeAuthorization);
	}
	Request->SetURL(Url);
	Request->SetVerb("POST");
	Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Request->SetHeader(TEXT("X-ProjectJ-Request-Id"), RequestContext.RequestId.ToString());
	Request->SetHeader(TEXT("X-ProjectJ-Request-Intent"), RequestContext.Intent == EProject_JBackendRequestIntent::Mutation ? TEXT("mutation") : TEXT("query"));
	if (RequestContext.HasIdempotencyKey())
	{
		Request->SetHeader(TEXT("X-ProjectJ-Idempotency-Key"), RequestContext.IdempotencyKey.ToString());
	}
	if (RequestContext.HasTransactionId())
	{
		Request->SetHeader(TEXT("X-ProjectJ-Transaction-Id"), RequestContext.TransactionId.ToString());
	}
	Request->SetContentAsString(Payload);
	Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);
	const auto Buffer = MakeShared<FProject_JGatewayResponseBuffer, ESPMode::ThreadSafe>(MaxResponseBytes);
	const TWeakPtr<IHttpRequest, ESPMode::ThreadSafe> WeakRequest = Request;
	auto& HttpManager = FHttpModule::Get().GetHttpManager();
	if (!Request->SetResponseBodyReceiveStreamDelegateV2(FHttpRequestStreamDelegateV2::CreateLambda(
		[Buffer, WeakRequest, &HttpManager](void* Data, int64& Length)
		{
			if (Buffer->Receive(Data, Length) != FProject_JGatewayResponseBuffer::EChunk::Reject) return;
			// The transport delivered this chunk. Reject its payload at the application
			// boundary without reporting a failed socket write. Cancel outside Serialize:
			// the HTTP stream lock is held and CancelRequest tears down that stream.
			HttpManager.AddHttpThreadTask([WeakRequest]()
			{
				if (const auto Active = WeakRequest.Pin(); Active && Active->GetStatus() == EHttpRequestStatus::Processing)
					Active->CancelRequest();
			});
		}))) return nullptr;

	Request->OnProcessRequestComplete().BindLambda([RequestContext, OnEnvelope, Buffer](FHttpRequestPtr RequestPtr, FHttpResponsePtr ResponsePtr, bool bConnectedSuccessfully)
	{
		auto Envelope = BuildResponseEnvelope(RequestContext, ResponsePtr, bConnectedSuccessfully, false);
		FString BufferedBody;
		if (!Buffer->Read(BufferedBody))
		{
			Envelope.bSucceeded = false;
			Envelope.bRetryable = false;
			Envelope.FailureKind = EProject_JBackendFailureKind::ResponseTooLarge;
			Envelope.ResponseData = TEXT("Gateway response exceeded byte limit");
			ApplyProjectJBackendOutcomePolicy(Envelope, true);
		}
		else if (ResponsePtr.IsValid() || !BufferedBody.IsEmpty())
		{
			Envelope.ResponseData = MoveTemp(BufferedBody);
		}
		OnEnvelope(Envelope);
	});

	return Request;
}
}

void UProject_JGatewaySubsystem::DispatchTrackedRequest(const FString& Endpoint, const FString& Payload,
	const FProject_JBackendRequestContext& InContext,
	TFunction<void(const FProject_JBackendResponseEnvelope&)> Completion,
	bool bNakamaRuntimeRequest)
{
	check(IsInGameThread());
	const auto Context = NormalizeRequestContext(InContext);
	// Both public response formats share the same preflight and failure priority.
	if (GatewayUrl.IsEmpty())
	{
		FProject_JBackendResponseEnvelope Response;
		Response.RequestContext = Context;
		Response.FailureKind = EProject_JBackendFailureKind::DispatchFailed;
		Response.ResponseData = TEXT("Gateway URL is not configured");
		Completion(Response); return;
	}
	if (!Context.IsValidForDispatch())
	{
		FProject_JBackendResponseEnvelope Response;
		Response.RequestContext = Context;
		Response.FailureKind = EProject_JBackendFailureKind::InvalidRequest;
		Response.ResponseData = TEXT("Mutation requires a stable idempotency key");
		Completion(Response); return;
	}
	FString RuntimeAuthorization;
	if (bNakamaRuntimeRequest)
	{
		const FString Key = FPlatformMisc::GetEnvironmentVariable(TEXT("PROJECT_J_NAKAMA_HTTP_KEY"));
		const UWorld* World = GetWorld();
		const FString LoopbackPrefix(TEXT("http://127.0.0.1:"));
		FString LocalPort = GatewayUrl.StartsWith(LoopbackPrefix) ? GatewayUrl.Mid(LoopbackPrefix.Len()) : FString();
		if (LocalPort.EndsWith(TEXT("/"))) { LocalPort.LeftChopInline(1, EAllowShrinking::No); }
		int32 Port = 0;
		const bool bLoopback = !LocalPort.IsEmpty() && LocalPort.IsNumeric()
			&& LexTryParseString(Port, *LocalPort) && Port > 0 && Port <= 65535;
		if (!World || World->GetNetMode() == NM_Client || Key.Len() < 16 || Key.Contains(TEXT(":"))
			|| GatewayUrl.Contains(TEXT("?")) || GatewayUrl.Contains(TEXT("#"))
			|| (!bLoopback && !GatewayUrl.StartsWith(TEXT("https://"), ESearchCase::IgnoreCase)))
		{
			FProject_JBackendResponseEnvelope Response;
			Response.RequestContext = Context;
			Response.FailureKind = EProject_JBackendFailureKind::InvalidRequest;
			Response.ResponseData = TEXT("Nakama runtime requests require a server, runtime key and secure endpoint");
			Completion(Response); return;
		}
		if (CachedNakamaRawKey != Key)
		{
			CachedNakamaRawKey = Key;
			CachedNakamaAuthHeader = TEXT("Basic ") + FBase64::Encode(Key + TEXT(":"));
		}
		RuntimeAuthorization = CachedNakamaAuthHeader;
	}
	const int32 ByteLimit = FMath::Clamp(MaxRequestBytes, 1, 16777216);
	if (!IsGatewayRouteValid(Endpoint) || Payload.Len() > ByteLimit || FTCHARToUTF8(*Payload, Payload.Len()).Length() > ByteLimit)
	{
		FProject_JBackendResponseEnvelope Response;
		Response.RequestContext = Context;
		Response.FailureKind = EProject_JBackendFailureKind::InvalidRequest;
		Response.ResponseData = TEXT("Invalid gateway route or request byte limit exceeded");
		Completion(Response); return;
	}
	const auto Tracker = RequestTracker;
	FGuid Ticket;
	const auto Admission = Tracker ? Tracker->Begin(Ticket) : ProjectJ::MMO::EAdmission::Closed;
	if (Admission != ProjectJ::MMO::EAdmission::Accepted)
	{
		FProject_JBackendResponseEnvelope Response;
		Response.RequestContext = Context;
		Response.FailureKind = Admission == ProjectJ::MMO::EAdmission::Capacity
			? EProject_JBackendFailureKind::Overloaded : EProject_JBackendFailureKind::Unavailable;
		Response.bRetryable = Admission == ProjectJ::MMO::EAdmission::Capacity;
		Completion(Response); return;
	}
	TWeakObjectPtr<UProject_JGatewaySubsystem> WeakThis(this);
	auto Finish = [WeakThis, Tracker, Ticket, Completion](const FProject_JBackendResponseEnvelope& Response)
	{
		check(IsInGameThread());
		// ProcessRequest failure and HTTP completion may race/reenter. Deliver once;
		// old-session completions after Deinitialize are deliberately suppressed.
		if (!Tracker->Complete(Ticket)) { return; }
		if (auto* Self = WeakThis.Get())
		{
			Self->ActiveRequests.Remove(Ticket);
			Completion(Response);
		}
	};
	auto Request = CreateGatewayRequest(GatewayUrl, Endpoint, Payload, Context, MaxResponseBytes, Finish, RuntimeAuthorization);
	if (!Request)
	{
		auto Response = BuildResponseEnvelope(Context, nullptr, false, true);
		Response.ResponseData = TEXT("Bounded gateway response streaming unavailable");
		Finish(Response); return;
	}
	Request->SetTimeout(FMath::Max(1.0f, RequestTimeoutSeconds));
	ActiveRequests.Add(Ticket, Request);
	if (!Request->ProcessRequest())
	{
		auto Response = BuildResponseEnvelope(Context, nullptr, false, true);
		Response.ResponseData = TEXT("Request dispatch failed");
		Finish(Response);
	}
}

void UProject_JGatewaySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	if (IsRunningDedicatedServer() && FParse::Param(FCommandLine::Get(), TEXT("ProjectJHosted")))
	{
		// Leave an incomplete deployment unavailable. Runtime requests still
		// require the ordinary HTTPS/loopback validation and runtime secret.
		GatewayUrl = FPlatformMisc::GetEnvironmentVariable(TEXT("PROJECT_J_GATEWAY_URL"));
	}
	RequestTracker = MakeShared<ProjectJ::MMO::FRequestTracker, ESPMode::ThreadSafe>(FMath::Clamp(MaxInFlightRequests, 1, 4096));
	// Telemetry is opt-in. The first accepted log schedules the existing GI timer.
}

void UProject_JGatewaySubsystem::Deinitialize()
{
	check(IsInGameThread());
	// Withdraw admission before cancellation can reenter; old completions remain closed.
	const auto ClosingTracker = MoveTemp(RequestTracker);
	if (ClosingTracker) { ClosingTracker->Close(); }
	if (UGameInstance* GameInstance = GetGameInstance())
	{
		GameInstance->GetTimerManager().ClearTimer(LogFlushTimerHandle);
	}
	// Close first so cancellation callbacks cannot mutate ActiveRequests during iteration.
	for (auto& Pair : ActiveRequests) { Pair.Value->CancelRequest(); }
	ActiveRequests.Reset();

	LogQueue.Reset();
	PendingLogFlushBatch.Reset();
	bLogFlushInFlight = false;
	CachedNakamaRawKey.Reset();
	CachedNakamaAuthHeader.Reset();

	Super::Deinitialize();
}

void UProject_JGatewaySubsystem::SendAsyncRequest(const FString& Endpoint, const FString& Payload, FOnBackendResponse OnResponse)
{
	SendAsyncRequestWithContext(Endpoint, Payload, FProject_JBackendRequestContext(), OnResponse);
}

void UProject_JGatewaySubsystem::SendAsyncRequestWithContext(
	const FString& Endpoint,
	const FString& Payload,
	const FProject_JBackendRequestContext& RequestContext,
	FOnBackendResponse OnResponse)
{
	DispatchTrackedRequest(Endpoint, Payload, RequestContext, [OnResponse](const FProject_JBackendResponseEnvelope& Envelope)
	{
		OnResponse.ExecuteIfBound(Envelope.bSucceeded, Envelope.ResponseData);
	});
}

void UProject_JGatewaySubsystem::SendAsyncRequestEnvelope(
	const FString& Endpoint,
	const FString& Payload,
	const FProject_JBackendRequestContext& RequestContext,
	FOnBackendEnvelopeResponse OnResponse)
{
	DispatchTrackedRequest(Endpoint, Payload, RequestContext, [OnResponse](const FProject_JBackendResponseEnvelope& Envelope)
	{
		OnResponse.ExecuteIfBound(Envelope);
	});
}

void UProject_JGatewaySubsystem::EnqueueRemoteLog(const FString& Message, const FString& Severity)
{
	if (!IsRemoteTelemetryEnabled())
	{
		return;
	}

	FLogPayload Payload;
	Payload.Message = Message.Left(FMath::Max(128, MaxRemoteLogMessageLength));
	Payload.Severity = Severity;
	LogQueue.Add(Payload);
	TrimRemoteLogQueue();
	ScheduleRemoteLogFlush();
}

bool UProject_JGatewaySubsystem::IsRemoteTelemetryEnabled() const
{
	// Do not inspect GI/world state or arm timers from logging workers or retired APIs.
	if (!IsInGameThread() || !RequestTracker) return false;
	const UWorld* World = GetWorld();
	return bEnableRemoteTelemetry &&
		!GatewayUrl.IsEmpty() &&
		GatewayUrl.StartsWith(TEXT("https://"), ESearchCase::IgnoreCase) &&
		World &&
		World->GetNetMode() != NM_Client;
}

void UProject_JGatewaySubsystem::ScheduleRemoteLogFlush()
{
	check(IsInGameThread());
	if (!RequestTracker || LogQueue.IsEmpty() || bLogFlushInFlight) return;
	if (UGameInstance* GameInstance = GetGameInstance())
	{
		FTimerManager& Timers = GameInstance->GetTimerManager();
		if (!Timers.IsTimerActive(LogFlushTimerHandle))
		{
			// Preserve the first batch deadline; no recurring job while idle/in flight.
			Timers.SetTimer(LogFlushTimerHandle, this, &UProject_JGatewaySubsystem::FlushRemoteLogs, RemoteLogFlushInterval, false);
		}
	}
}

void UProject_JGatewaySubsystem::FlushRemoteLogs()
{
	check(IsInGameThread());
	if (UGameInstance* GameInstance = GetGameInstance())
	{
		GameInstance->GetTimerManager().ClearTimer(LogFlushTimerHandle);
	}
	if (!RequestTracker || LogQueue.Num() == 0) return;
	if (bLogFlushInFlight) return;

	Swap(PendingLogFlushBatch, LogQueue);

	TSharedRef<FJsonObject> RootObject = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> LogValues;
	LogValues.Reserve(PendingLogFlushBatch.Num());
	for (const FLogPayload& Log : PendingLogFlushBatch)
	{
		TSharedRef<FJsonObject> LogObject = MakeShared<FJsonObject>();
		LogObject->SetStringField(TEXT("severity"), Log.Severity);
		LogObject->SetStringField(TEXT("message"), Log.Message);
		LogValues.Add(MakeShared<FJsonValueObject>(LogObject));
	}
	RootObject->SetArrayField(TEXT("logs"), LogValues);

	FString Payload;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Payload);
	FJsonSerializer::Serialize(RootObject, Writer);

	bLogFlushInFlight = true;

	FProject_JBackendRequestContext RequestContext;
	RequestContext.RequestId = FProject_JRequestId::NewId();

	FOnBackendEnvelopeResponse ResponseDelegate;
	ResponseDelegate.BindDynamic(this, &UProject_JGatewaySubsystem::HandleRemoteLogFlushEnvelopeResponse);
	SendAsyncRequestEnvelope(TEXT("telemetry"), Payload, RequestContext, ResponseDelegate);
}

void UProject_JGatewaySubsystem::HandleRemoteLogFlushEnvelopeResponse(const FProject_JBackendResponseEnvelope& Response)
{
	bLogFlushInFlight = false;

	if (Response.bSucceeded)
	{
		PendingLogFlushBatch.Reset();
		ScheduleRemoteLogFlush();
		return;
	}

	if (Response.bRetryable)
	{
		LogQueue.Insert(PendingLogFlushBatch, 0);
	}
	PendingLogFlushBatch.Reset();
	TrimRemoteLogQueue();
	ScheduleRemoteLogFlush();
}

void UProject_JGatewaySubsystem::TrimRemoteLogQueue()
{
	if (LogQueue.Num() > MaxQueuedRemoteLogs)
	{
		LogQueue.RemoveAt(0, LogQueue.Num() - MaxQueuedRemoteLogs);
	}
}
