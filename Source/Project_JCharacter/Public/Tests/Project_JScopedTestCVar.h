#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"

namespace ProjectJ::Tests
{
// A/B tests change a setting repeatedly. Replace only our own temporary
// entry and verify that the original value AND its source survive the test.
class FScopedIntCVar
{
public:
	FScopedIntCVar(FAutomationTestBase& InTest, IConsoleVariable& InVariable, FName InTag)
		: Test(InTest), Variable(InVariable), Tag(InTag), Value(Variable.GetInt()),
		  Priority(Variable.GetFlags() & ECVF_SetByMask) {}
	FScopedIntCVar(const FScopedIntCVar&) = delete;
	FScopedIntCVar& operator=(const FScopedIntCVar&) = delete;

	void Set(int32 Candidate) const
	{
		Variable.Set(Candidate, ECVF_SetByTemp, Tag);
		Test.TestEqual(*FString::Printf(TEXT("%s applied test value"), *Tag.ToString()), Variable.GetInt(), Candidate);
	}

	~FScopedIntCVar()
	{
		Variable.Unset(ECVF_SetByTemp, Tag);
		Test.TestEqual(*FString::Printf(TEXT("%s restored value"), *Tag.ToString()), Variable.GetInt(), Value);
		Test.TestEqual(*FString::Printf(TEXT("%s restored priority"), *Tag.ToString()), uint32(Variable.GetFlags() & ECVF_SetByMask), Priority);
	}

private:
	FAutomationTestBase& Test;
	IConsoleVariable& Variable;
	const FName Tag;
	const int32 Value;
	const uint32 Priority;
};
}
#endif
