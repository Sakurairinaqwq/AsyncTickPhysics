#include "AsyncTickTestObjects.h"
#include "AsyncTickFunctions.h"
#include "Components/PrimitiveComponent.h"
#include "Modules/ModuleManager.h"
#include "Tests/AutomationCommon.h"
#include "Physics/Experimental/PhysScene_Chaos.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, AsyncTickPhysicsTests)

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncTickScaleTest, "AsyncTickPhysics.Performance.WorldTick",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter)

bool FAsyncTickScaleTest::RunTest(const FString& Parameters)
{
	constexpr int32 NumComponents = 1000;
	constexpr float Step = 1.0f / 60.0f;
	constexpr int32 NumBlueprintPawns = 100;
	for (const int32 Mode : { 0, 1, 2, 3, 4 })
	{
		FTestWorldWrapper TestWorld;
		if (!TestWorld.CreateTestWorld(EWorldType::Game))
		{
			TestWorld.ForwardErrorMessages(this);
			return false;
		}
		AActor* Owner = TestWorld.GetTestWorld()->SpawnActor<AActor>();
		UAsyncTickTestComponent* Probe = nullptr;
		for (int32 Index = 0; (Mode == 1 || Mode == 2) && Index < NumComponents; ++Index)
		{
			UAsyncTickActorComponent* Component = nullptr;
			if (Mode == 1)
			{
				Component = NewObject<UAsyncTickActorComponent>(Owner);
			}
			else
			{
				Probe = NewObject<UAsyncTickTestComponent>(Owner);
				Component = Probe;
			}
			Component->RegisterComponent();
		}
		UPrimitiveComponent* Sample = nullptr;
		if (Mode == 3 || Mode == 4)
		{
			UClass* PawnClass = LoadClass<AAsyncTickPawn>(nullptr, TEXT("/AsyncTickPhysics/Blueprints/ATP_TestPawn.ATP_TestPawn_C"));
			if (!TestNotNull(TEXT("Blueprint benchmark pawn"), PawnClass))
			{
				return false;
			}
			for (int32 Index = 0; Index < NumBlueprintPawns; ++Index)
			{
				const FVector Location(0., Index * 300., 0.);
				auto* Pawn = TestWorld.GetTestWorld()->SpawnActor<AAsyncTickPawn>(PawnClass, Location, FRotator::ZeroRotator);
				if (!TestNotNull(TEXT("Spawn example"), Pawn))
				{
					return false;
				}
				Sample = CastChecked<UPrimitiveComponent>(Pawn->GetRootComponent());
				Sample->SetEnableGravity(false);
				if (Mode == 4)
				{
					Pawn->SetAsyncTickEnabled(false);
					TestTrue(TEXT("Queue continuous acceleration"), UAsyncTickFunctions::ATP_SetContinuousForce(Sample, FVector(180., 65., 0.), true));
				}
			}
		}
		if (!TestWorld.BeginPlayInTestWorld())
		{
			TestWorld.ForwardErrorMessages(this);
			return false;
		}
		for (int32 Frame = 0; Frame < 30; ++Frame)
		{
			TestWorld.TickTestWorld(Step);
		}
		// Optional isolated baseline measurement. Broadcasting a scene delegate also
		// invokes handlers from other plugins, so opt in only in a clean test project.
		if (FParse::Param(FCommandLine::Get(), TEXT("ATPMeasurePreTick")))
		{
			FPhysScene* Scene = TestWorld.GetTestWorld()->GetPhysicsScene();
			if (!TestNotNull(TEXT("Physics scene"), Scene))
			{
				return false;
			}
			TArray<double> PrepTimes;
			for (int32 Batch = 0; Batch < 9; ++Batch)
			{
				const double Start = FPlatformTime::Seconds();
				for (int32 Frame = 0; Frame < 1000; ++Frame)
				{
					Scene->OnPhysScenePreTick.Broadcast(Scene, Step);
				}
				PrepTimes.Add((FPlatformTime::Seconds() - Start) * 1.e6 / 1000.0);
			}
			PrepTimes.Sort();
			AddInfo(FString::Printf(TEXT("PreTick mode=%d median=%.3f us/call range=%.3f..%.3f"),
				Mode, PrepTimes[4], PrepTimes[0], PrepTimes.Last()));
		}
		TArray<double> Times;
		for (int32 Batch = 0; Batch < 9; ++Batch)
		{
			const double Start = FPlatformTime::Seconds();
			for (int32 Frame = 0; Frame < 60; ++Frame)
			{
				TestWorld.TickTestWorld(Step);
			}
			Times.Add((FPlatformTime::Seconds() - Start) * 1.e6 / 60.0);
		}
		Times.Sort();
		if (Sample)
		{
			TestTrue(TEXT("Blueprint force was applied"), Sample->GetPhysicsLinearVelocity().X > 1.);
		}
		const TCHAR* Names[] = { TEXT("empty"), TEXT("no_event"), TEXT("native"), TEXT("blueprint"), TEXT("continuous") };
		const int32 Counts[] = { 0, NumComponents, NumComponents, NumBlueprintPawns, NumBlueprintPawns };
		AddInfo(FString::Printf(TEXT("WorldTick mode=%s count=%d median=%.2f us/frame range=%.2f..%.2f steps=%d"),
			Names[Mode], Counts[Mode], Times[4], Times[0], Times.Last(), Probe ? Probe->Steps : 0));
		if (Probe)
		{
			TestTrue(TEXT("Physics dispatched all batches"), Probe->Steps >= 540);
		}
		TestWorld.EndPlayInTestWorld();
		TestWorld.ForwardErrorMessages(this);
	}
	return true;
}

#endif

