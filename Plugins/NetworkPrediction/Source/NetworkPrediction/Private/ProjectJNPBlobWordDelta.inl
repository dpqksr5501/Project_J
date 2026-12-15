// Copyright Epic Games, Inc. All Rights Reserved.
// Private bounded transport codec. No model precision/cadence changes.
#include "Iris/Serialization/NetBitStreamReader.h"
#include "Iris/Serialization/NetBitStreamWriter.h"

namespace UE::Net::ProjectJNPBlobDelta
{
static constexpr uint32 MaxBlobBits = FReplicationProxy::MaxNumBits;
static constexpr uint32 MaxWords = (MaxBlobBits + 31U) / 32U;
static constexpr uint32 MaxMaskWords = (MaxWords + 31U) / 32U;
static_assert(MaxBlobBits == 16384U);

struct FPlan
{
    uint32 ChangedWordMask[MaxMaskWords];
    uint32 EncodedBits;
};

static uint32 SignificantBitsInWord(uint32 NumBits, uint32 WordIndex)
{
    return FMath::Min(32U, NumBits - WordIndex * 32U);
}

static uint32 SignificantMask(uint32 BitCount)
{
    // BitCount is locally derived in [1,32], never a network-controlled shift.
    return BitCount == 32U ? ~0U : ((1U << BitCount) - 1U);
}

// Each nonzero full word has either a literal or an independent window of
// 1..6 nibbles. No history other than the acknowledged baseline is required.
// Partial tails always use their exact width.
struct FXorWindow
{
    uint32 Shift, Width;
    static FXorWindow ForDelta(uint32 Delta)
    {
        checkSlow(Delta != 0U);
        const uint32 Start = FPlatformMath::CountTrailingZeros(Delta) & ~3U;
        const uint32 End = 32U - (FPlatformMath::CountLeadingZeros(Delta) & ~3U);
        return {Start, End - Start};
    }
    bool IsCompact() const { return Width <= 24U; }
};

static uint32 DeltaCost(uint32 Delta, uint32 Bits)
{
    if (!Delta) return 0U;
    if (Bits != 32U) return Bits;
    const auto Window = FXorWindow::ForDelta(Delta);
    return Window.IsCompact() ? 7U + Window.Width : 33U;
}

// Current and Prev must each have ceil(NumBits/32) readable words.
// Plan is local scratch, independent of any replication baseline lifetime.
static bool BuildPlan(const uint32* Current, const uint32* Prev, uint32 NumBits, FPlan& Plan)
{
    Plan = FPlan{};
    if (!Current || !Prev || NumBits == 0U || NumBits > MaxBlobBits)
    {
        return false;
    }
    const uint32 WordCount = (NumBits + 31U) / 32U;
    Plan.EncodedBits = WordCount; // One bounded mask bit per data word.
    for (uint32 WordIndex = 0U; WordIndex < WordCount; ++WordIndex)
    {
        const uint32 WordBits = SignificantBitsInWord(NumBits, WordIndex);
        const uint32 Delta = (Current[WordIndex] ^ Prev[WordIndex]) & SignificantMask(WordBits);
        if (Delta != 0U)
        {
            Plan.ChangedWordMask[WordIndex / 32U] |= 1U << (WordIndex % 32U);
            Plan.EncodedBits += DeltaCost(Delta, WordBits);
        }
    }
    return true;
}

// A variable-length field can shift the entire tail by a few bits. Predict
// words before a split from the beginning and those after it from the end.
// No protocol padding, shared mutable scratch, or reads outside Prev.
static uint32 BaselineWord(const uint32* Prev, uint32 PrevBits, int32 Start)
{
    if (Start <= -32 || Start >= static_cast<int32>(PrevBits)) return 0U;
    const uint32 Offset = static_cast<uint32>(FMath::Max(Start, 0));
    const uint32 Index = Offset / 32U;
    const uint32 Shift = Offset % 32U;
    uint32 Value = Prev[Index] >> Shift;
    if (Shift && (Index + 1U) * 32U < PrevBits)
        Value |= Prev[Index + 1U] << (32U - Shift);
    Value &= SignificantMask(FMath::Min(32U, PrevBits - Offset));
    return Start < 0 ? Value << uint32(-Start) : Value;
}

static uint32 SplitWidth(uint32 NumBits)
{
    return FMath::CeilLogTwo((NumBits + 31U) / 32U + 1U);
}

static bool AlignBaseline(const uint32* Prev, uint32 PrevBits, uint32 NumBits, uint32 Split, uint32* Out)
{
    if (!Prev || !Out || !PrevBits || PrevBits > MaxBlobBits || !NumBits || NumBits > MaxBlobBits) return false;
    const uint32 Count = (NumBits + 31U) / 32U;
    if (Split > Count) return false;
    for (uint32 I = 0; I < Count; ++I)
    {
        const int32 Offset = int32(I * 32U) + (I < Split ? 0 : int32(PrevBits) - int32(NumBits));
        Out[I] = BaselineWord(Prev, PrevBits, Offset);
    }
    return true;
}

// Compare both alignments once. Keep two compact masks instead of rebuilding a
// full aligned baseline and rescanning it for every recipient and retry.
static bool PlanResize(const uint32* Current, uint32 NumBits, const uint32* Prev, uint32 PrevBits,
                       uint32& Split, FPlan& Plan)
{
    if (!Current || !Prev || !PrevBits || PrevBits > MaxBlobBits || !NumBits || NumBits > MaxBlobBits) return false;
    const uint32 Count = (NumBits + 31U) / 32U;
    uint32 PrefixMask[MaxMaskWords] = {};
    Plan = FPlan{};
    Plan.EncodedBits = Count + SplitWidth(NumBits);
    int32 Best = 0, Extra = 0;
    Split = 0;
    for (uint32 I = 0; I < Count; ++I)
    {
        const int32 Start = int32(I * 32U);
        const uint32 Width = SignificantBitsInWord(NumBits, I);
        const uint32 Mask = SignificantMask(Width);
        const uint32 PrefixCost = DeltaCost((Current[I] ^ BaselineWord(Prev, PrevBits, Start)) & Mask, Width);
        const uint32 SuffixCost = DeltaCost((Current[I] ^ BaselineWord(Prev, PrevBits, Start + int32(PrevBits) - int32(NumBits))) & Mask, Width);
        const uint32 Bit = 1U << (I % 32U);
        if (PrefixCost) PrefixMask[I / 32U] |= Bit;
        if (SuffixCost)
        {
            Plan.ChangedWordMask[I / 32U] |= Bit;
            Plan.EncodedBits += SuffixCost;
        }
        Extra += int32(PrefixCost) - int32(SuffixCost);
        if (Extra < Best) { Split = I + 1U; Best = Extra; }
    }
    Plan.EncodedBits -= uint32(-Best);
    const uint32 Full = Split / 32U;
    if (Full) FMemory::Memcpy(Plan.ChangedWordMask, PrefixMask, Full * sizeof(uint32));
    if (const uint32 Partial = Split % 32U)
    {
        const uint32 Mask = SignificantMask(Partial);
        Plan.ChangedWordMask[Full] = (PrefixMask[Full] & Mask) | (Plan.ChangedWordMask[Full] & ~Mask);
    }
    return true;
}

struct FResizeAlignment
{
    uint32 Split1 = 0U;
    uint32 Split2 = 0U;
    int32 MidShift = 0;
    bool bUseMidShift = false;
};

static constexpr uint32 MidShiftBits = 7U;
static constexpr int32 MidShiftBias = 64;
static constexpr int32 MinMidShift = -64;
static constexpr int32 MaxMidShift = 63;

static int32 AlignedBitOffset(uint32 WordIndex, uint32 NumBits, uint32 PrevBits, const FResizeAlignment& Align)
{
    const int32 Base = int32(WordIndex * 32U);
    if (!Align.bUseMidShift)
    {
        return Base + (WordIndex < Align.Split1 ? 0 : int32(PrevBits) - int32(NumBits));
    }
    if (WordIndex < Align.Split1) return Base;
    if (WordIndex < Align.Split2) return Base + Align.MidShift;
    return Base + int32(PrevBits) - int32(NumBits);
}

static bool AlignBaselineResized(const uint32* Prev, uint32 PrevBits, uint32 NumBits, const FResizeAlignment& Align, uint32* Out)
{
    if (!Prev || !Out || !PrevBits || PrevBits > MaxBlobBits || !NumBits || NumBits > MaxBlobBits) return false;
    const uint32 Count = (NumBits + 31U) / 32U;
    if (Align.Split1 > Count || (Align.bUseMidShift && (Align.Split2 > Count || Align.Split1 > Align.Split2 ||
        Align.MidShift < MinMidShift || Align.MidShift > MaxMidShift))) return false;
    for (uint32 I = 0; I < Count; ++I)
    {
        Out[I] = BaselineWord(Prev, PrevBits, AlignedBitOffset(I, NumBits, PrevBits, Align));
    }
    return true;
}

static bool PlanResizeTwoSplit(const uint32* Current, uint32 NumBits, const uint32* Prev, uint32 PrevBits,
                               FResizeAlignment& Align, FPlan& Plan)
{
    uint32 SingleSplit = 0U;
    if (!PlanResize(Current, NumBits, Prev, PrevBits, SingleSplit, Plan)) return false;
    Align = FResizeAlignment{SingleSplit, SingleSplit, 0, false};
    Plan.EncodedBits += 1U; // bUseMidShift header flag

    const uint32 Count = (NumBits + 31U) / 32U;
    const uint32 HeaderBase = Count + 1U + SplitWidth(NumBits);
    const uint32 TwoSplitHeader = Count + 1U + 2U * SplitWidth(NumBits) + MidShiftBits;
    // Only search for an intermediate bit shift when two independent field resizes leave substantial residual bits.
    if (Count > 64U || Plan.EncodedBits <= TwoSplitHeader + 16U || Plan.EncodedBits <= HeaderBase + 64U)
    {
        return true;
    }

    uint32 Widths[64];
    uint32 Masks[64];
    int32 PrefixSum[65];
    int32 SuffixSum[65];
    PrefixSum[0] = 0;
    const int32 TailShift = int32(PrevBits) - int32(NumBits);
    for (uint32 I = 0; I < Count; ++I)
    {
        Widths[I] = SignificantBitsInWord(NumBits, I);
        Masks[I] = SignificantMask(Widths[I]);
        const int32 Start = int32(I * 32U);
        const uint32 PC = DeltaCost((Current[I] ^ BaselineWord(Prev, PrevBits, Start)) & Masks[I], Widths[I]);
        PrefixSum[I + 1] = PrefixSum[I] + int32(PC);
    }
    SuffixSum[Count] = 0;
    for (int32 I = int32(Count) - 1; I >= 0; --I)
    {
        const int32 Start = I * 32 + TailShift;
        const uint32 SC = DeltaCost((Current[I] ^ BaselineWord(Prev, PrevBits, Start)) & Masks[I], Widths[I]);
        SuffixSum[I] = SuffixSum[I + 1] + int32(SC);
    }

    int32 BestBody = int32(Plan.EncodedBits) - int32(TwoSplitHeader);
    int32 BestShift = 0;
    uint32 BestS1 = 0U;
    uint32 BestS2 = 0U;
    bool bFoundBetter = false;

    for (int32 Shift = MinMidShift; Shift <= MaxMidShift; ++Shift)
    {
        if (Shift == 0 || Shift == TailShift) continue;
        int32 MidSum = 0;
        int32 BestPrefMinusMid = PrefixSum[0] - MidSum;
        uint32 CandidateS1 = 0U;
        for (uint32 K = 0; K < Count; ++K)
        {
            const uint32 MC = DeltaCost((Current[K] ^ BaselineWord(Prev, PrevBits, int32(K * 32U) + Shift)) & Masks[K], Widths[K]);
            MidSum += int32(MC);
            const int32 PrefMinusMid = PrefixSum[K + 1] - MidSum;
            if (PrefMinusMid < BestPrefMinusMid)
            {
                BestPrefMinusMid = PrefMinusMid;
                CandidateS1 = K + 1;
            }
            const int32 TotalBody = BestPrefMinusMid + MidSum + SuffixSum[K + 1];
            if (TotalBody < BestBody)
            {
                BestBody = TotalBody;
                BestShift = Shift;
                BestS1 = CandidateS1;
                BestS2 = K + 1;
                bFoundBetter = true;
            }
        }
    }

    if (!bFoundBetter) return true;

    Align = FResizeAlignment{BestS1, BestS2, BestShift, true};
    Plan = FPlan{};
    Plan.EncodedBits = TwoSplitHeader;
    for (uint32 I = 0; I < Count; ++I)
    {
        const uint32 Predictor = BaselineWord(Prev, PrevBits, AlignedBitOffset(I, NumBits, PrevBits, Align));
        const uint32 Delta = (Current[I] ^ Predictor) & Masks[I];
        if (Delta != 0U)
        {
            Plan.ChangedWordMask[I / 32U] |= 1U << (I % 32U);
            Plan.EncodedBits += DeltaCost(Delta, Widths[I]);
        }
    }
    return true;
}

static bool WriteResized(FNetBitStreamWriter& Writer, const uint32* Current, const uint32* Prev,
                         uint32 NumBits, const FPlan& Plan, uint32 PrevBits, const FResizeAlignment& Align)
{
    if (!Current || !Prev || NumBits == 0U || NumBits > MaxBlobBits || !PrevBits || PrevBits > MaxBlobBits)
    {
        return false;
    }
    const uint32 WordCount = (NumBits + 31U) / 32U;
    Writer.WriteBitStream(Plan.ChangedWordMask, 0U, WordCount);
    for (uint32 Base = 0U; Base < WordCount && !Writer.IsOverflown(); Base += 32U)
    {
        uint32 Mask = Plan.ChangedWordMask[Base / 32U] & SignificantMask(FMath::Min(32U, WordCount - Base));
        while (Mask && !Writer.IsOverflown())
        {
            const uint32 WordIndex = Base + FPlatformMath::CountTrailingZeros(Mask);
            Mask &= Mask - 1U;
            const uint32 WordBits = SignificantBitsInWord(NumBits, WordIndex);
            const uint32 Predictor = BaselineWord(Prev, PrevBits, AlignedBitOffset(WordIndex, NumBits, PrevBits, Align));
            const uint32 Delta = Current[WordIndex] ^ Predictor;
            if (WordBits == 32U)
            {
                const auto Window = FXorWindow::ForDelta(Delta);
                if (Writer.WriteBool(Window.IsCompact()))
                {
                    Writer.WriteBits((Window.Shift / 4U) | ((Window.Width / 4U - 1U) << 3U), 6U);
                    Writer.WriteBits(Delta >> Window.Shift, Window.Width);
                    continue;
                }
            }
            Writer.WriteBits(Delta, WordBits);
        }
    }
    return !Writer.IsOverflown();
}

static bool ReadResized(FNetBitStreamReader& Reader, const uint32* Prev, uint32 NumBits, uint32* Out,
                        uint32 PrevBits, const FResizeAlignment& Align)
{
    if (!Prev || !Out || Out == Prev || NumBits == 0U || NumBits > MaxBlobBits || !PrevBits || PrevBits > MaxBlobBits)
    {
        return false;
    }
    const uint32 WordCount = (NumBits + 31U) / 32U;
    uint32 ChangedWordMask[MaxMaskWords] = {};
    Reader.ReadBitStream(ChangedWordMask, WordCount);
    if (Reader.IsOverflown())
    {
        return false;
    }
    const uint32 Last = WordCount - 1U;
    ChangedWordMask[Last / 32U] &= SignificantMask(Last % 32U + 1U);
    if (!AlignBaselineResized(Prev, PrevBits, NumBits, Align, Out)) return false;
    for (uint32 Base = 0U; Base < WordCount; Base += 32U)
    {
        for (uint32 Mask = ChangedWordMask[Base / 32U]; Mask; Mask &= Mask - 1U)
        {
            const uint32 WordIndex = Base + FPlatformMath::CountTrailingZeros(Mask);
            const uint32 WordBits = SignificantBitsInWord(NumBits, WordIndex);
            if (WordBits == 32U && Reader.ReadBool())
            {
                const uint32 Header = Reader.ReadBits(6U);
                const uint32 Shift = (Header & 7U) * 4U;
                const uint32 Width = ((Header >> 3U) + 1U) * 4U;
                if (Width > 24U || Shift + Width > 32U) return false;
                Out[WordIndex] ^= Reader.ReadBits(Width) << Shift;
            }
            else Out[WordIndex] ^= Reader.ReadBits(WordBits);
            if (Reader.IsOverflown()) return false;
        }
    }
    Out[Last] &= SignificantMask(SignificantBitsInWord(NumBits, Last));
    return !Reader.IsOverflown();
}

// The caller selects this only if Plan.EncodedBits < NumBits. Otherwise full.
// Length/mode/common exports are outside this body and identical for both modes.
static bool Write(FNetBitStreamWriter& Writer, const uint32* Current, const uint32* Prev,
                  uint32 NumBits, const FPlan& Plan, uint32 PrevBits = 0, uint32 Split = 0)
{
    if (!Current || !Prev || NumBits == 0U || NumBits > MaxBlobBits || PrevBits > MaxBlobBits)
    {
        return false;
    }
    const uint32 WordCount = (NumBits + 31U) / 32U;
    Writer.WriteBitStream(Plan.ChangedWordMask, 0U, WordCount);
    for (uint32 Base = 0U; Base < WordCount && !Writer.IsOverflown(); Base += 32U)
    {
        uint32 Mask = Plan.ChangedWordMask[Base / 32U] & SignificantMask(FMath::Min(32U, WordCount - Base));
        while (Mask && !Writer.IsOverflown())
        {
            const uint32 WordIndex = Base + FPlatformMath::CountTrailingZeros(Mask);
            Mask &= Mask - 1U;
            const uint32 WordBits = SignificantBitsInWord(NumBits, WordIndex);
            // Only changed words need the XOR predictor. The unshifted path
            // still reads directly from the original, equally sized baseline.
            const uint32 Predictor = PrevBits ? BaselineWord(Prev, PrevBits,
                int32(WordIndex * 32U) + (WordIndex < Split ? 0 : int32(PrevBits) - int32(NumBits))) : Prev[WordIndex];
            const uint32 Delta = Current[WordIndex] ^ Predictor;
            if (WordBits == 32U)
            {
                const auto Window = FXorWindow::ForDelta(Delta);
                if (Writer.WriteBool(Window.IsCompact()))
                {
                    Writer.WriteBits((Window.Shift / 4U) | ((Window.Width / 4U - 1U) << 3U), 6U);
                    Writer.WriteBits(Delta >> Window.Shift, Window.Width);
                    continue;
                }
            }
            Writer.WriteBits(Delta, WordBits);
        }
    }
    return !Writer.IsOverflown();
}

// Prev is an acked, immutable baseline. Out is caller-owned temporary scratch.
// The caller commits Out to target dynamic storage ONLY after successful decode.
// All malformed/truncated paths leave Prev untouched and return false.
static bool Read(FNetBitStreamReader& Reader, const uint32* Prev, uint32 NumBits, uint32* Out,
                 uint32 PrevBits = 0, uint32 Split = 0)
{
    if (!Prev || !Out || Out == Prev || NumBits == 0U || NumBits > MaxBlobBits)
    {
        return false;
    }
    const uint32 WordCount = (NumBits + 31U) / 32U;
    uint32 ChangedWordMask[MaxMaskWords] = {};
    Reader.ReadBitStream(ChangedWordMask, WordCount);
    if (Reader.IsOverflown())
    {
        return false;
    }

    const uint32 Last = WordCount - 1U;
    ChangedWordMask[Last / 32U] &= SignificantMask(Last % 32U + 1U);
    // A truncated mask or window may only modify the scratch copy.
    if (PrevBits)
    {
        if (!AlignBaseline(Prev, PrevBits, NumBits, Split, Out)) return false;
    }
    else FMemory::Memcpy(Out, Prev, WordCount * sizeof(uint32));
    for (uint32 Base = 0U; Base < WordCount; Base += 32U)
    {
        for (uint32 Mask = ChangedWordMask[Base / 32U]; Mask; Mask &= Mask - 1U)
        {
            const uint32 WordIndex = Base + FPlatformMath::CountTrailingZeros(Mask);
            const uint32 WordBits = SignificantBitsInWord(NumBits, WordIndex);
            if (WordBits == 32U && Reader.ReadBool())
            {
                const uint32 Header = Reader.ReadBits(6U);
                const uint32 Shift = (Header & 7U) * 4U;
                const uint32 Width = ((Header >> 3U) + 1U) * 4U;
                if (Width > 24U || Shift + Width > 32U) return false;
                Out[WordIndex] ^= Reader.ReadBits(Width) << Shift;
            }
            else Out[WordIndex] ^= Reader.ReadBits(WordBits);
            if (Reader.IsOverflown()) return false;
        }
    }
    Out[Last] &= SignificantMask(SignificantBitsInWord(NumBits, Last));
    return !Reader.IsOverflown();
}
} // namespace UE::Net::ProjectJNPBlobDelta
