#pragma once

#include "CoreMinimal.h"

// A single-cell fixture payload. Never serialize a UObject, replicated handle,
// struct padding or a platform-dependent FName into a public row.
struct FProjectJPublicMotionRow
{
	bool Encode(uint32 Slot, uint16 Generation, const FVector& CellRelativeCm, double Yaw,
		uint8 Motion, uint16 Action, uint8 Progress, uint8 Status)
	{
		if (!Slot || Slot > MAX_uint16 || !Generation || !FMath::IsFinite(Yaw) || (!Action && Progress)) return false;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const double Cm = CellRelativeCm[Axis];
			if (!FMath::IsFinite(Cm) || Cm < -32768. || Cm > 32767.) return false;
		}
		Put(0, uint16(Slot));
		Put(2, Generation);
		for (int32 Axis = 0; Axis < 3; ++Axis)
			Put(4 + Axis * 2, uint16(FMath::RoundToInt(CellRelativeCm[Axis])));
		Data[10] = FRotator::CompressAxisToByte(FRotator::ClampAxis(Yaw));
		Data[11] = Motion;
		Put(12, Action);
		Data[14] = Progress;
		Data[15] = Status;
		return true;
	}

	bool Matches(uint32 Slot, uint16 Generation) const { return Slot && Generation && Read(0) == Slot && Read(2) == Generation; }
	FVector PositionCm() const { return FVector(Coordinate(4), Coordinate(6), Coordinate(8)); }
	double YawDegrees() const { return FRotator::DecompressAxisFromByte(Data[10]); }
	uint8 MotionFlags() const { return Data[11]; }
	uint16 ActionId() const { return Read(12); }
	uint8 ActionProgress() const { return Data[14]; }
	uint8 PublicStatus() const { return Data[15]; }

private:
	uint8 Data[16] = {};
	void Put(int32 Offset, uint16 Value)
	{
		Data[Offset] = uint8(Value);
		Data[Offset + 1] = uint8(Value >> 8);
	}
	uint16 Read(int32 Offset) const { return uint16(Data[Offset]) | (uint16(Data[Offset + 1]) << 8); }
	int32 Coordinate(int32 Offset) const { return int32(Read(Offset) ^ 0x8000) - 32768; }
};
static_assert(sizeof(FProjectJPublicMotionRow) == 16);
