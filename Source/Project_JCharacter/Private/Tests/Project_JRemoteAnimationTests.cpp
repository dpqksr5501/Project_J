#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/Project_JRemoteAnimation.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJRemotePoseWindowTest,
	"ProjectJ.PlayerLocomotion.RemotePoseWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProjectJRemotePoseWindowTest::RunTest(const FString&)
{
	ProjectJ::Animation::FRemotePoseWindow Window;
	Window.BeginUpdate(4, false);
	TestFalse(TEXT("First pose is authored"), Window.Admit(5, 8, 2, false));
	Window.Observe(true);
	Window.BeginUpdate(5, true);
	TestTrue(TEXT("Verified continuous window"), Window.Admit(5, 8, 2, false));
	TestFalse(TEXT("Audit still uses the graph"), Window.Admit(5, 8, 2, true));
	Window.Observe(false);
	Window.BeginUpdate(6, true);
	Window.Observe(true);
	TestFalse(TEXT("Mismatch latches inside this interval"), Window.Admit(5, 8, 2, false));
	TestFalse(TEXT("A new montage needs verification"), Window.Admit(6, 8, 2, false));
	Window.Observe(true);
	TestTrue(TEXT("Independent montage can qualify"), Window.Admit(6, 8, 2, false));
	TestFalse(TEXT("New source invalidates match"), Window.Admit(6, 9, 2, false));
	Window.Observe(true);
	TestFalse(TEXT("New LOD invalidates match"), Window.Admit(6, 9, 1, false));
	Window.Observe(true);
	Window.BeginUpdate(8, true);
	TestFalse(TEXT("Lost frame invalidates match"), Window.Admit(6, 9, 1, false));
	Window.Observe(true);
	Window.BeginUpdate(9, false);
	TestFalse(TEXT("Release or protected role closes window"), Window.Admit(6, 9, 1, false));
	Window.Observe(true);
	Window.BeginUpdate(9, true);
	TestFalse(TEXT("Second update in same frame"), Window.Admit(6, 9, 1, false));
	return true;
}
#endif
