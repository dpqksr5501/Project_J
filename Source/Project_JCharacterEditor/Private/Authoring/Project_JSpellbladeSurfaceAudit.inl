using FShoulderAuditWriter = TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>;

void WriteShoulderAuditTransform(FShoulderAuditWriter& Writer, const FString& Name, const FTransform& Transform)
{
	const FVector P = Transform.GetLocation(), S = Transform.GetScale3D();
	const FQuat Q = Transform.GetRotation();
	Writer.WriteArrayStart(Name);
	for (double Value : {P.X, P.Y, P.Z, Q.X, Q.Y, Q.Z, Q.W, S.X, S.Y, S.Z}) { Writer.WriteValue(Value); }
	Writer.WriteArrayEnd();
}

bool SaveShoulderAudit(const FString& Suffix, const FString& Json)
{
	const FString Filename = TEXT("SpellbladeCombatNext/SpellbladeShoulderSurface_") + Suffix + TEXT(".json");
	return FFileHelper::SaveStringToFile(Json, *(FPaths::ProjectSavedDir() / Filename), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

bool ExportShoulderSurface(const USkeletalMesh* Body, const FString& Part, TArray<FName>* PoseBones = nullptr, bool bFullSurface = false)
{
	const auto* Model = Body ? Body->GetImportedModel() : nullptr;
	if (!Model || Model->LODModels.IsEmpty()) { return false; }
	const FReferenceSkeleton& Skeleton = Body->GetRefSkeleton();
	const int32 NeckIndex = Skeleton.FindBoneIndex(TEXT("neck_01"));
	if (NeckIndex == INDEX_NONE)
	{
		UE_LOG(LogTemp, Error, TEXT("Shoulder surface mesh has no deform neck: %s"), *Body->GetPathName());
		return false;
	}
	TArray<FTransform> BindPose = Skeleton.GetRefBonePose();
	for (int32 Index = 1; Index < BindPose.Num(); ++Index)
	{
		BindPose[Index] *= BindPose[Skeleton.GetParentIndex(Index)];
	}

	const FSkeletalMeshLODModel& Lod = Model->LODModels[0];
	const double MinZ = BindPose[NeckIndex].GetLocation().Z - 35.;
	FString Json;
	const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json);
	TSet<int32> InfluencingBones;
	InfluencingBones.Add(NeckIndex);
	Writer->WriteObjectStart();
	Writer->WriteValue(TEXT("mesh"), Body->GetPathName());
	Writer->WriteValue(TEXT("neck"), Skeleton.GetBoneName(NeckIndex).ToString());
	Writer->WriteArrayStart(TEXT("sections"));
	for (const FSkelMeshSection& Section : Lod.Sections)
	{
		if (Section.bDisabled || Section.HasClothingData()) { continue; }
		TArray<FIntVector> Triangles;
		TSet<int32> VertexIndices;
		for (uint32 Tri = 0; Tri < Section.NumTriangles; ++Tri)
		{
			const uint32 BaseIndex = Section.BaseIndex + 3 * Tri;
			if (!Lod.IndexBuffer.IsValidIndex(BaseIndex + 2)) { return false; }
			const int32 A = Lod.IndexBuffer[BaseIndex] - Section.BaseVertexIndex;
			const int32 B = Lod.IndexBuffer[BaseIndex + 1] - Section.BaseVertexIndex;
			const int32 C = Lod.IndexBuffer[BaseIndex + 2] - Section.BaseVertexIndex;
			if (!Section.SoftVertices.IsValidIndex(A) || !Section.SoftVertices.IsValidIndex(B)
				|| !Section.SoftVertices.IsValidIndex(C)) { return false; }
			const auto& V = Section.SoftVertices;
			if (!bFullSurface && FMath::Max3(V[A].Position.Z, V[B].Position.Z, V[C].Position.Z) < MinZ) { continue; }
			Triangles.Emplace(A, B, C);
			VertexIndices.Add(A);
			VertexIndices.Add(B);
			VertexIndices.Add(C);
		}
		if (Triangles.IsEmpty()) { continue; }
		Writer->WriteObjectStart();
		if (!Body->GetMaterials().IsValidIndex(Section.MaterialIndex)) { return false; }
		const FSkeletalMaterial& Material = Body->GetMaterials()[Section.MaterialIndex];
		Writer->WriteValue(TEXT("slot"), Material.MaterialSlotName.ToString());
		Writer->WriteArrayStart(TEXT("triangles"));
		for (const FIntVector& Triangle : Triangles)
		{
			Writer->WriteArrayStart();
			for (int32 Vertex : {Triangle.X, Triangle.Y, Triangle.Z}) { Writer->WriteValue(Vertex); }
			Writer->WriteArrayEnd();
		}
		Writer->WriteArrayEnd();
		Writer->WriteObjectStart(TEXT("vertices"));
		for (int32 Index = 0; Index < Section.SoftVertices.Num(); ++Index)
		{
			if (!VertexIndices.Contains(Index)) { continue; }
			const FSoftSkinVertex& Vertex = Section.SoftVertices[Index];
			Writer->WriteArrayStart(LexToString(Index));
			for (float Value : {Vertex.Position.X, Vertex.Position.Y, Vertex.Position.Z}) { Writer->WriteValue(Value); }
			for (int32 I = 0; I < UE_ARRAY_COUNT(Vertex.InfluenceWeights); ++I)
			{
				const uint16 Weight = Vertex.InfluenceWeights[I];
				if (!Weight) { continue; }
				const int32 LocalBone = Vertex.InfluenceBones[I];
				if (!Section.BoneMap.IsValidIndex(LocalBone)) { return false; }
				const int32 Bone = Section.BoneMap[LocalBone];
				InfluencingBones.Add(Bone);
				Writer->WriteValue(Bone);
				Writer->WriteValue(int32(Weight));
			}
			Writer->WriteArrayEnd();
		}
		Writer->WriteObjectEnd();
		Writer->WriteObjectEnd();
	}
	Writer->WriteArrayEnd();
	Writer->WriteObjectStart(TEXT("bones"));
	for (int32 Bone : InfluencingBones)
	{
		if (!BindPose.IsValidIndex(Bone)) { return false; }
		const FName Name = Skeleton.GetBoneName(Bone);
		if (PoseBones) { PoseBones->AddUnique(Name); }
		Writer->WriteObjectStart(LexToString(Bone));
		Writer->WriteValue(TEXT("name"), Name.ToString());
		const int32 Parent = Skeleton.GetParentIndex(Bone);
		Writer->WriteValue(TEXT("parent"), Parent != INDEX_NONE ? Skeleton.GetBoneName(Parent).ToString() : FString());
		WriteShoulderAuditTransform(*Writer, TEXT("bind"), BindPose[Bone]);
		Writer->WriteObjectEnd();
	}
	Writer->WriteObjectEnd();
	Writer->WriteObjectEnd();
	if (!Writer->Close()) { return false; }
	UE_LOG(LogTemp, Display, TEXT("SpellbladeShoulderSurface %s: %d influencing bones"), *Part, InfluencingBones.Num());
	return SaveShoulderAudit(Part, Json);
}

bool WriteShoulderAuditClip(FShoulderAuditWriter& Writer, const FString& Label, UAnimSequence& Clip,
	USkeletalMesh& Mesh, TConstArrayView<FName> Bones)
{
	FAnimPoseEvaluationOptions Options;
	Options.OptionalSkeletalMesh = &Mesh;
	Options.bShouldRetarget = false;
	const double Length = Clip.GetPlayLength();
	const int32 Samples = FMath::CeilToInt(Length * 30.);
	if (Samples < 1) { return false; }
	Writer.WriteArrayStart(Label);
	for (int32 Sample = 0; Sample <= Samples; ++Sample)
	{
		const double Time = Length * Sample / Samples;
		FAnimPose Pose;
		UAnimPoseExtensions::GetAnimPoseAtTime(&Clip, Time, Options, Pose);
		if (!Pose.IsValid()) { return false; }
		Writer.WriteObjectStart();
		Writer.WriteValue(TEXT("t"), Time);
		Writer.WriteObjectStart(TEXT("bones"));
		for (FName Bone : Bones)
		{
			WriteShoulderAuditTransform(Writer, Bone.ToString(),
				UAnimPoseExtensions::GetBonePose(Pose, Bone, EAnimPoseSpaces::World));
		}
		Writer.WriteObjectEnd();
		Writer.WriteObjectEnd();
	}
	Writer.WriteArrayEnd();
	return true;
}

// Shoulder sampling is intentionally limited to the authored comparison
// set. Grip checks below instead follow every live skill and montage.
bool AuditCastShoulderStages(bool bActions)
{
	auto* Body = Asset<USkeletalMesh>(TEXT("/Game/Characters/Spellblade/Meshes/SK_Spellblade_Leader"));
	TArray<FName> Bones;
	if (!Body || !ExportShoulderSurface(Body, TEXT("Current"), &Bones) || Bones.IsEmpty()) return false;
	FString Json;
	const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json);
	Writer->WriteObjectStart();
	Writer->WriteValue(TEXT("mesh"), Body->GetPathName());
	Writer->WriteObjectStart(TEXT("clips"));
	const auto Write = [&](const FString& Path)
	{
		auto* Clip = Asset<UAnimSequence>(Path);
		return Clip && Clip->GetSkeleton() == Body->GetSkeleton() &&
			WriteShoulderAuditClip(*Writer, Clip->GetName(), *Clip, *Body, Bones);
	};
	if (bActions)
	{
		for (const TCHAR* Name : {TEXT("Draw"), TEXT("Sheathe")})
		{
			if (!Write(Sequences + TEXT("DirectBody/Equipment/AS_Spellblade_Longblade_Direct_") + Name)) return false;
		}
		for (const TCHAR* Name : {TEXT("BasicCut01"), TEXT("BasicCut02"), TEXT("BasicCut03Ground"), TEXT("MovementDash")})
		{
			if (!Write(Sequences + TEXT("DirectBody/CombatRevision/AS_Spellblade_Longblade_Direct_") + Name)) return false;
		}
	}
	else
	{
		for (const TCHAR* Name : {TEXT("Buff"), TEXT("CastLeft"), TEXT("CastRight")})
		{
			if (!Write(CastPerformancePath + Name)) return false;
		}
	}
	Writer->WriteObjectEnd();
	Writer->WriteObjectEnd();
	return Writer->Close() && SaveShoulderAudit(bActions ? TEXT("ActionPoses") : TEXT("CastPoses"), Json);
}

bool AuditLongbladeGripFrames(const UProject_JCombatStyleDefinition& Style, const UBlendSpace& Blend)
{
	auto* Body = Asset<USkeletalMesh>(TEXT("/Game/Characters/Spellblade/Meshes/SK_Spellblade_Leader"));
	const auto* Weapon = Asset<USkeletalMesh>(TEXT("/Game/Weapons/Spellblade/SK_Spellblade_longblade"));
	const auto* Tip = Weapon ? Weapon->FindSocket(TEXT("WeaponGroundProbe_Tip")) : nullptr;
	const auto* Grip = Weapon ? Weapon->FindSocket(TEXT("WeaponGrip_L")) : nullptr;
	const auto* Defaults = StanceBodyDefaults();
	const auto* Hands = Defaults ? Defaults->HandGripProfile.Get() : nullptr;
	const auto* Palm = Hands && Body ? Body->FindSocket(Hands->Calibration.SecondaryPalmSocketName) : nullptr;
	FTransform Mount;
	TArray<UAnimSequence*> Clips;
	if (!Body || !Weapon || !Tip || !Grip || !Palm || Palm->BoneName != TEXT("hand_l")
		|| !ResolveStanceWeaponMount(*Body, *Weapon, Mount)
		|| Tip->BoneName != Weapon->GetRefSkeleton().GetBoneName(0) || Grip->BoneName != Tip->BoneName
		|| !GatherLongbladeMotions(Style, Blend, *Body, Clips)) return false;

	// Report the raw support-hand gap, even on deliberately one-handed clips.
	// Contact windows and runtime IK are evaluated separately in PIE.
	const FTransform Offhand = Hands->Calibration.SecondaryHandOffset * Grip->GetSocketLocalTransform() * Mount;
	const FVector TipInHand = (Tip->GetSocketLocalTransform() * Mount).GetLocation();
	FAnimPoseEvaluationOptions Options;
	Options.OptionalSkeletalMesh = Body;
	Options.bShouldRetarget = false;
	FString Json;
	const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json);
	Writer->WriteObjectStart();
	Writer->WriteValue(TEXT("body"), Body->GetPathName());
	Writer->WriteArrayStart(TEXT("clips"));
	for (const auto* Clip : Clips)
	{
		const double Duration = Clip->GetPlayLength();
		const int32 Samples = FMath::Max(1, FMath::CeilToInt(Duration * 60.));
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("clip"), Clip->GetPathName());
		Writer->WriteArrayStart(TEXT("samples"));
		FQuat Previous = FQuat::Identity;
		double PeakStep = 0.;
		for (int32 Sample = 0; Sample <= Samples; ++Sample)
		{
			const double Time = Duration * Sample / Samples;
			FAnimPose Pose;
			UAnimPoseExtensions::GetAnimPoseAtTime(Clip, Time, Options, Pose);
			if (!Pose.IsValid()) return false;
			const auto Right = UAnimPoseExtensions::GetBonePose(Pose, TEXT("hand_r"), EAnimPoseSpaces::World);
			const auto Left = UAnimPoseExtensions::GetBonePose(Pose, TEXT("hand_l"), EAnimPoseSpaces::World);
			const auto Wrist = UAnimPoseExtensions::GetBonePose(Pose, TEXT("hand_r"), EAnimPoseSpaces::Local);
			if (Right.ContainsNaN() || Left.ContainsNaN() || Wrist.ContainsNaN()) return false;
			const double Step = Sample ? FMath::RadiansToDegrees(Previous.AngularDistance(Wrist.GetRotation())) : 0.;
			Previous = Wrist.GetRotation();
			PeakStep = FMath::Max(PeakStep, Step);
			Writer->WriteObjectStart();
			Writer->WriteValue(TEXT("t"), Time);
			Writer->WriteValue(TEXT("wrist_step_deg"), Step);
			Writer->WriteValue(TEXT("tip_z_cm"), Right.TransformPosition(TipInHand).Z);
			Writer->WriteValue(TEXT("raw_support_gap_cm"), FVector::Distance(
				(Palm->GetSocketLocalTransform() * Left).GetLocation(), (Offhand * Right).GetLocation()));
			Writer->WriteObjectEnd();
		}
		Writer->WriteArrayEnd();
		Writer->WriteValue(TEXT("max_wrist_step_deg"), PeakStep);
		Writer->WriteObjectEnd();
	}
	Writer->WriteArrayEnd();
	Writer->WriteObjectEnd();
	UE_LOG(LogTemp, Display, TEXT("SpellbladeGripFrames measured %d authored clips"), Clips.Num());
	return Writer->Close() && FFileHelper::SaveStringToFile(Json,
		*(FPaths::ProjectSavedDir() / TEXT("SpellbladeCombatNext/SpellbladeActionArcGripFrames.json")));
}

bool FitLongbladeSheatheArc(UAnimSequence& Clip, USkeletalMesh& Body, FVector TipInHand, FVector GripInHand,
	const FAnimSegment& Segment, const FAnimNotifyEvent& Cue, bool bApply)
{
	const FName Hand(TEXT("hand_r")), Lower(TEXT("lowerarm_r"));
	const auto& Ref = Body.GetRefSkeleton();
	const int32 LowerIndex = Ref.FindBoneIndex(Lower), HandIndex = Ref.FindBoneIndex(Hand);
	if (LowerIndex <= 0 || HandIndex <= 0 || Ref.GetParentIndex(HandIndex) != LowerIndex) { return false; }
	const FName Parent = Ref.GetBoneName(Ref.GetParentIndex(LowerIndex));
	const double Handoff = Segment.ConvertTrackPosToAnimPos(Cue.GetTriggerTime());
	const double End = Handoff - .40;
	constexpr double Fade = .08;
	const double FullUntil = End - Fade;
	// Reserve the clearance lost when the backward locomotion pose is blended.
	constexpr double KeyHeight = 34.;
	constexpr double ContinuousHeight = 30.;
	if (End <= Segment.AnimStartTime || Clip.GetPlayLength() < Segment.AnimEndTime) { return false; }

	const auto* Model = Clip.GetDataModel();
	if (!Model || !Model->IsValidBoneTrackName(Lower)) { return false; }
	TArray<FTransform> Keys;
	Model->GetBoneTrackTransforms(Lower, Keys);
	if (Keys.Num() != Model->GetNumberOfKeys() || Keys.Num() < 2) { return false; }
	FAnimPoseEvaluationOptions Options;
	Options.OptionalSkeletalMesh = &Body;
	Options.bShouldRetarget = false;
	const auto Read = [](const FAnimPose& Pose, FName Bone)
	{
		return UAnimPoseExtensions::GetBonePose(Pose, Bone, EAnimPoseSpaces::World);
	};
	const int32 Intervals = FMath::CeilToInt(Handoff * 120.);
	TArray<double> Times;
	for (int32 Index = 0; Index <= Intervals; ++Index) { Times.Add(Handoff * Index / Intervals); }
	double ExistingHeight = TNumericLimits<double>::Max();
	double ExistingGlobalHeight = ExistingHeight;
	for (const double Time : Times)
	{
		FAnimPose Pose;
		UAnimPoseExtensions::GetAnimPoseAtTime(&Clip, Time, Options, Pose);
		if (!Pose.IsValid()) { return false; }
		const double Height = Read(Pose, Hand).TransformPosition(TipInHand).Z;
		ExistingGlobalHeight = FMath::Min(ExistingGlobalHeight, Height);
		if (Time <= FullUntil) { ExistingHeight = FMath::Min(ExistingHeight, Height); }
	}
	if (ExistingHeight >= ContinuousHeight && ExistingGlobalHeight >= 6.)
	{
		UE_LOG(LogTemp, Display, TEXT("SpellbladeWeaponArc %s already clears at %.2f cm"), *Clip.GetName(), ExistingHeight);
		return true;
	}
	double WorstAngle = 0.;
	int32 Changed = 0;
	for (int32 Key = 0; Key < Keys.Num(); ++Key)
	{
		const double Time = Model->GetFrameRate().AsSeconds(FFrameTime(Key));
		if (Time > FullUntil + Fade) { break; }
		const double Weight = 1. - FMath::SmoothStep(FullUntil, FullUntil + Fade, Time);
		FAnimPose Pose;
		UAnimPoseExtensions::GetAnimPoseAtFrame(&Clip, Key, Options, Pose);
		if (!Pose.IsValid()) { return false; }
		const FTransform Wrist = Read(Pose, Hand);
		const FVector Tip = Wrist.TransformPosition(TipInHand);
		const FTransform Original = Read(Pose, Lower);
		FTransform Elbow = Original;
		FQuat Raise;
		if (!RaiseWeaponTipAtElbow(Tip, KeyHeight, Elbow, Raise)) { return false; }
		if (Raise.IsIdentity() || Weight <= 0.) { continue; }
		Elbow.SetRotation(FQuat::Slerp(Original.GetRotation(), Elbow.GetRotation(), Weight).GetNormalized());
		WorstAngle = FMath::Max(WorstAngle, FMath::RadiansToDegrees(Raise.GetAngle()) * Weight);
		Keys[Key] = Elbow.GetRelativeTransform(Read(Pose, Parent));
		++Changed;
	}
	if (Changed == 0)
	{
		UE_LOG(LogTemp, Error, TEXT("SpellbladeWeaponArc %s needs clearance outside its editable window"), *Clip.GetName());
		return false;
	}
	auto* Candidate = DuplicateObject<UAnimSequence>(&Clip, GetTransientPackage());
	if (!Candidate || !SetTrack(*Candidate, Lower, Keys)) { return false; }

	FVector Before(TNumericLimits<double>::Max()), After = Before;
	double MaxWristShift = 0., MaxHandoffShift = 0., MinTime = 0.;
	double EditableHeight = TNumericLimits<double>::Max();
	for (const double Time : Times)
	{
		FAnimPose Original, Adjusted;
		UAnimPoseExtensions::GetAnimPoseAtTime(&Clip, Time, Options, Original);
		UAnimPoseExtensions::GetAnimPoseAtTime(Candidate, Time, Options, Adjusted);
		if (!Original.IsValid() || !Adjusted.IsValid()) { return false; }
		const FTransform OldHand = Read(Original, Hand), NewHand = Read(Adjusted, Hand);
		const auto Measure = [&](const FTransform& Wrist)
		{
			const FVector Tip = Wrist.TransformPosition(TipInHand), Grip = Wrist.TransformPosition(GripInHand);
			const FVector Head = Read(Original, TEXT("head")).GetLocation();
			const FVector Neck = Read(Original, TEXT("neck_01")).GetLocation();
			return FVector(FVector::Distance(Head, FMath::ClosestPointOnSegment(Head, Grip, Tip)),
				FVector::Distance(Neck, FMath::ClosestPointOnSegment(Neck, Grip, Tip)), Tip.Z);
		};
		Before = Before.ComponentMin(Measure(OldHand));
		const FVector NewClearance = Measure(NewHand);
		if (NewClearance.Z < After.Z) { MinTime = Time; }
		After = After.ComponentMin(NewClearance);
		if (Time <= FullUntil) { EditableHeight = FMath::Min(EditableHeight, NewClearance.Z); }
		MaxWristShift = FMath::Max(MaxWristShift, FVector::Distance(OldHand.GetLocation(), NewHand.GetLocation()));
		if (Time > End + .05)
		{
			MaxHandoffShift = FMath::Max(MaxHandoffShift,
				FVector::Distance(OldHand.TransformPosition(TipInHand), NewHand.TransformPosition(TipInHand)));
		}
	}
	UE_LOG(LogTemp, Display, TEXT("SpellbladeWeaponArc fit %s tip %.2f -> %.2f at %.3f (editable %.2f), head %.2f -> %.2f, neck %.2f -> %.2f, elbow %.2f deg, wrist %.2f, handoff %.3f, keys %d"),
		*Clip.GetName(), Before.Z, After.Z, MinTime, EditableHeight, Before.X, After.X, Before.Y, After.Y, WorstAngle, MaxWristShift,
		MaxHandoffShift, Changed);
	// The source is sampled at its native key rate. Keep the continuous
	// trajectory above the reserved clearance even between those keys.
	const bool bValid = After.Z >= 6. && EditableHeight >= ContinuousHeight && After.X >= Before.X - 1. && After.Y >= Before.Y - 1.
		&& WorstAngle <= 28. && MaxWristShift <= 15. && MaxHandoffShift <= .02;
	return bValid && (!bApply || (SetTrack(Clip, Lower, Keys) && Save(&Clip)));
}

bool AuditLongbladeWeaponArc(const FString& Params, const UProject_JCombatStyleDefinition& Style)
{
	auto* Current = Asset<USkeletalMesh>(TEXT("/Game/Characters/Spellblade/Meshes/SK_Spellblade_Leader"));
	const auto* Weapon = Asset<USkeletalMesh>(TEXT("/Game/Weapons/Spellblade/SK_Spellblade_longblade"));
	const auto* Tip = Weapon ? Weapon->FindSocket(TEXT("WeaponGroundProbe_Tip")) : nullptr;
	const auto* Grip = Weapon ? Weapon->FindSocket(TEXT("WeaponGrip_R_Aligned")) : nullptr;
	const auto* Light = Style.ComboDefinition->FindNode(Tag(TEXT("Combo.Spellblade.Light.1")));
	const auto* Attack = Light ? Light->AttackDefinition.Get() : nullptr;
	const auto* Sheathe = Asset<UAnimMontage>(Montages + TEXT("Equipment/AM_Spellblade_Longblade_Sheathe"));
	FTransform WeaponInHand;
	if (!Current || !Tip || !Grip || !Attack || !Attack->Montage || !Sheathe
		|| !ResolveStanceWeaponMount(*Current, *Weapon, WeaponInHand)) { return false; }
	const bool bApply = FParse::Param(*Params, TEXT("ApplyLongbladeWeaponArc"));
	if (bApply || FParse::Param(*Params, TEXT("TrialLongbladeWeaponArc")))
	{
		FString Role;
		if (!FParse::Value(*Params, TEXT("ArcRole="), Role)) { return false; }
		if (Role != TEXT("Sheathe") || Sheathe->SlotAnimTracks.Num() != 1
			|| Sheathe->SlotAnimTracks[0].AnimTrack.AnimSegments.Num() != 1) { return false; }
		const auto& Segment = Sheathe->SlotAnimTracks[0].AnimTrack.AnimSegments[0];
		auto* Clip = Cast<UAnimSequence>(Segment.GetAnimReference());
		const auto* Cue = Sheathe->Notifies.FindByPredicate([](const FAnimNotifyEvent& Notify)
		{
			return Notify.NotifyName == TEXT("Project_JWeaponPresentation");
		});
		return Clip && Cue && FitLongbladeSheatheArc(*Clip, *Current,
			(Tip->GetSocketLocalTransform() * WeaponInHand).GetLocation(), (Grip->GetSocketLocalTransform() * WeaponInHand).GetLocation(),
			Segment, *Cue, bApply);
	}

	UE_LOG(LogTemp, Display, TEXT("SpellbladeWeaponArc contact Attack=%s baked=%d offset=%s"),
		*Attack->GetPathName(), Attack->MeleeTrajectory.bEnabled, *Attack->HitSpec.CanonicalBladeTipOffset.ToCompactString());

	// Sample each active segment in its own time range. A montage may now
	// consist of trimmed strikes followed by a separate return segment.
	FAnimPoseEvaluationOptions Options;
	Options.OptionalSkeletalMesh = Current;
	Options.bShouldRetarget = false;
	const FVector TipInHand = (Tip->GetSocketLocalTransform() * WeaponInHand).GetLocation();
	const FVector GripInHand = (Grip->GetSocketLocalTransform() * WeaponInHand).GetLocation();
	for (const FName Bone : {FName(TEXT("hand_r")), FName(TEXT("ball_l")), FName(TEXT("ball_r"))})
		if (Current->GetRefSkeleton().FindBoneIndex(Bone) == INDEX_NONE) return false;

	const UAnimMontage* MontagesToAudit[] = {Attack->Montage.Get(), Sheathe};
	for (const auto* Montage : MontagesToAudit)
	{
		if (Montage->SlotAnimTracks.IsEmpty()) return false;
		for (const auto& Slot : Montage->SlotAnimTracks)
		{
			if (Slot.AnimTrack.AnimSegments.IsEmpty()) return false;
			for (const auto& Segment : Slot.AnimTrack.AnimSegments)
			{
				const auto* Clip = Cast<UAnimSequence>(Segment.GetAnimReference());
				if (!Clip || Clip->GetSkeleton() != Current->GetSkeleton()) return false;
				const double Length = Segment.GetEndPos() - Segment.StartPos;
				if (!FMath::IsFinite(Length) || Length <= 0.) return false;
				const int32 Samples = FMath::CeilToInt(Length * 120.);
				FVector MinTip(0., 0., TNumericLimits<double>::Max());
				double MinTime = 0., MinRelative = TNumericLimits<double>::Max(), MinHit = TNumericLimits<double>::Max();
				FVector GripAtMin = FVector::ZeroVector;
				bool bHitSampled = false;
				for (int32 Sample = 0; Sample <= Samples; ++Sample)
				{
					const float Time = Segment.StartPos + float(Length * Sample / Samples);
					FAnimPose Pose;
					UAnimPoseExtensions::GetAnimPoseAtTime(Clip, Segment.ConvertTrackPosToAnimPos(Time), Options, Pose);
					if (!Pose.IsValid()) return false;
					const auto Read = [&](FName Bone) { return UAnimPoseExtensions::GetBonePose(Pose, Bone, EAnimPoseSpaces::World); };
					const auto Hand = Read(TEXT("hand_r"));
					const FVector Position = Hand.TransformPosition(TipInHand);
					const double Floor = FMath::Min(Read(TEXT("ball_l")).GetLocation().Z, Read(TEXT("ball_r")).GetLocation().Z);
					if (Position.ContainsNaN() || !FMath::IsFinite(Floor)) return false;
					MinRelative = FMath::Min(MinRelative, Position.Z - Floor);
					for (const auto& Notify : Montage->Notifies)
					{
						if (Time >= Notify.GetTriggerTime() && Time <= Notify.GetEndTriggerTime() &&
							Cast<UProject_JAnimNotifyState_MeleeHit>(Notify.NotifyStateClass))
						{
							bHitSampled = true;
							MinHit = FMath::Min(MinHit, Position.Z);
						}
					}
					if (Position.Z >= MinTip.Z) continue;
					MinTip = Position;
					MinTime = Time;
					GripAtMin = Hand.TransformPosition(GripInHand);
				}
				UE_LOG(LogTemp, Display, TEXT("SpellbladeWeaponArc montage=%s clip=%s tip=%s time=%.3f grip=%s relative=%.2f hitSampled=%d hit=%.2f"),
					*Montage->GetName(), *Clip->GetName(), *MinTip.ToCompactString(), MinTime, *GripAtMin.ToCompactString(),
					MinRelative, bHitSampled, bHitSampled ? MinHit : 0.);
			}
		}
	}
	return true;
}
