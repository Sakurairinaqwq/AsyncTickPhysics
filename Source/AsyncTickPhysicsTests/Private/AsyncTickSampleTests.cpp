#include "AsyncTickPawn.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/WorldSettings.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncTickSampleTest, "AsyncTickPhysics.Functional.Sample",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAsyncTickSampleTest::RunTest(const FString& Parameters)
{
	UWorld* Map = LoadObject<UWorld>(nullptr, TEXT("/AsyncTickPhysics/Maps/ATP_Test.ATP_Test"));
	if (!TestNotNull(TEXT("Example map"), Map))
	{
		return false;
	}
	int32 NumMeshes = 0;
	for (TActorIterator<AStaticMeshActor> It(Map); It; ++It)
	{
		TestTrue(TEXT("Mesh reference"), It->GetStaticMeshComponent()->GetStaticMesh() != nullptr);
		++NumMeshes;
	}
	TestTrue(TEXT("Ground and walls"), NumMeshes >= 5);
	TestTrue(TEXT("Player start"), !!TActorIterator<APlayerStart>(Map));
	const UClass* GameMode = Map->GetWorldSettings()->DefaultGameMode;
	if (!TestNotNull(TEXT("Example game mode"), GameMode))
	{
		return false;
	}
	UClass* PawnClass = GameMode->GetDefaultObject<AGameModeBase>()->DefaultPawnClass;
	if (!TestTrue(TEXT("Example inherits AsyncTickPawn"), PawnClass && PawnClass->IsChildOf(AAsyncTickPawn::StaticClass())))
	{
		return false;
	}
	FTestWorldWrapper World;
	if (!World.CreateTestWorld(EWorldType::Game))
	{
		World.ForwardErrorMessages(this);
		return false;
	}
	auto* Pawn = World.GetTestWorld()->SpawnActor<AAsyncTickPawn>(PawnClass);
	if (!TestNotNull(TEXT("Blueprint pawn"), Pawn))
	{
		return false;
	}
	auto* Mesh = Cast<UStaticMeshComponent>(Pawn->GetRootComponent());
	if (!TestTrue(TEXT("Simulated root mesh"), Mesh && Mesh->GetStaticMesh() && Mesh->IsSimulatingPhysics()))
	{
		return false;
	}
	if (!World.BeginPlayInTestWorld())
	{
		World.ForwardErrorMessages(this);
		return false;
	}
	for (int32 Frame = 0; Frame < 30; ++Frame)
	{
		World.TickTestWorld(1.f / 60.f);
	}
	const FVector Velocity = Mesh->GetPhysicsLinearVelocity();
	TestTrue(TEXT("AsyncTick Blueprint applied horizontal force"), Velocity.X > 1. && Velocity.Y > 1.);
	World.EndPlayInTestWorld();
	World.ForwardErrorMessages(this);
	return true;
}

#endif

