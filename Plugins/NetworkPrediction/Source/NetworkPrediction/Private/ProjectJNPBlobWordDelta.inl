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
