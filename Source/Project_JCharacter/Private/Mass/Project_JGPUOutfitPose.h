#pragma once

#include "Animation/AnimRuntimeTransformProviderData.h"

namespace ProjectJ::Crowd
{
inline bool WriteCrowdMontagePose(UAnimRuntimeTransformProviderData& Provider, int32 Track,
	TConstArrayView<FMatrix44f> Matrices, bool bResetHistory)
{
	// The runtime provider retains the last submitted buffer for motion
	// vectors. Only a new lease or discontinuity duplicates its current pose.
	const auto Allocation = Provider.UpdateTrack(Track, bResetHistory
		? EPreviousBoneTransformUpdateMode::DuplicateCurrentToPrevious : EPreviousBoneTransformUpdateMode::None);
	if (!Allocation.IsValid() || Allocation.Current->Num() != Matrices.Num()) return false;
	Allocation.Current->SetRevisionNumber(GFrameNumber);
	auto Out = Allocation.Current->GetTransforms();
	for (int32 Index = 0; Index < Out.Num(); ++Index)
		StoreCompressedBoneTransform(Out[Index], Matrices[Index]);
	return true;
}
}
