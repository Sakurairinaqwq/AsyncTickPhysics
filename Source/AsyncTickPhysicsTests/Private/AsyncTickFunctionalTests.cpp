#include "AsyncTickTestObjects.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AsyncTickFunctions.h"
#include "Async/Async.h"
#include "Components/BoxComponent.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Tests/AutomationCommon.h"
#include <limits>

namespace
{
	constexpr float FrameTime = 1.f / 60.f;
	using FATP = UAsyncTickFunctions;

	void TickFrames(FTestWorldWrapper& World, int32 Count)
	{
		for (int32 Frame = 0; Frame < Count; ++Frame)
		{
			World.TickTestWorld(FrameTime);
		}
	}

	void WaitForPhysics(FTestWorldWrapper& World)
	{
		if (UWorld* TestWorld = World.GetTestWorld())
		{
			if (FPhysScene* Scene = TestWorld->GetPhysicsScene())
			{
				if (Chaos::FPBDRigidsSolver* Solver = Scene->GetSolver())
				{
					Solver->WaitOnPendingTasks_External();
				}
			}
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncTickLifecycleTest, "AsyncTickPhysics.Functional.Lifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAsyncTickLifecycleTest::RunTest(const FString& Parameters)
{
	FTestWorldWrapper World;
	if (!World.CreateTestWorld(EWorldType::Game))
	{
		World.ForwardErrorMessages(this);
		return false;
	}
	auto* Pawn = World.GetTestWorld()->SpawnActor<AAsyncTickTestPawn>();
	auto* Component = NewObject<UAsyncTickTestComponent>(Pawn);
	Component->RegisterComponent();
	auto* Dormant = NewObject<UAsyncTickTestComponent>(Pawn);
	Dormant->SetAutoActivate(false);
	Dormant->RegisterComponent();
	bool bGameThread = true;
	bool bPositiveDelta = true;
	Component->OnStep = [&](float DeltaTime)
	{
		bGameThread &= IsInGameThread();
		bPositiveDelta &= DeltaTime > 0.f;
	};
	if (!World.BeginPlayInTestWorld())
	{
		World.ForwardErrorMessages(this);
		return false;
	}
	TickFrames(World, 10);
	TestTrue(TEXT("Pawn receives physics steps"), Pawn->Steps > 0);
	TestTrue(TEXT("Component receives physics steps"), Component->Steps > 0);
	TestTrue(TEXT("Events run on the game thread"), bGameThread);
	TestTrue(TEXT("Simulation delta is positive"), bPositiveDelta);
	TestEqual(TEXT("Exactly one component step per pawn step"), Component->Steps, Pawn->Steps);
	TestEqual(TEXT("Auto activation off"), Dormant->Steps, 0);
	Component->Deactivate();
	Dormant->Activate();
	const int32 BeforePause = Component->Steps;
	TickFrames(World, 5);
	TestEqual(TEXT("Inactive component is skipped"), Component->Steps, BeforePause);
	TestTrue(TEXT("Activation starts physics tick"), Dormant->Steps > 0);
	Component->Activate();
	Component->Activate(true);
	const int32 BeforeResume = Pawn->Steps;
	TickFrames(World, 5);
	TestEqual(TEXT("No duplicate tick on reactivation"), Component->Steps - BeforePause, Pawn->Steps - BeforeResume);
	Component->UnregisterComponent();
	const int32 BeforeUnregister = Component->Steps;
	TickFrames(World, 5);
	TestEqual(TEXT("Unregistered component is skipped"), Component->Steps, BeforeUnregister);
	Component->RegisterComponent();
	TickFrames(World, 5);
	TestTrue(TEXT("Re-registration restores tick"), Component->Steps > BeforeUnregister);
	const int32 BeforeSelfDeactivate = Component->Steps;
	Component->OnStep = [Component](float) { Component->Deactivate(); };
	TickFrames(World, 3);
	TestEqual(TEXT("Deactivating inside a step is safe"), Component->Steps, BeforeSelfDeactivate + 1);
	Component->OnStep = nullptr;
	Component->Activate();
	TickFrames(World, 3);
	TestTrue(TEXT("Reactivation after a deferred removal"), Component->Steps > BeforeSelfDeactivate + 1);
	Component->OnStep = [Dormant](float) { Dormant->Deactivate(); };
	Dormant->OnStep = [Component](float) { Component->Deactivate(); };
	TickFrames(World, 3);
	TestTrue(TEXT("A step may deactivate its peer"), Component->IsActive() != Dormant->IsActive());
	Component->OnStep = nullptr;
	Dormant->OnStep = nullptr;
	Component->Activate();
	const int32 BeforeDestroy = Component->Steps;
	Component->DestroyComponent();
	TickFrames(World, 4);
	TestEqual(TEXT("Destroy stops tick"), Component->Steps, BeforeDestroy);
	const int32 LastPawnStep = Pawn->Steps;
	Pawn->Destroy();
	TickFrames(World, 4);
	TestEqual(TEXT("Destroyed pawn stops ticking"), Pawn->Steps, LastPawnStep);
	World.EndPlayInTestWorld();
	World.ForwardErrorMessages(this);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncTickMutationTest, "AsyncTickPhysics.Functional.RegistrationDuringStep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAsyncTickMutationTest::RunTest(const FString& Parameters)
{
	FTestWorldWrapper World;
	if (!World.CreateTestWorld(EWorldType::Game) || !World.BeginPlayInTestWorld())
	{
		World.ForwardErrorMessages(this);
		return false;
	}
	AActor* Owner = World.GetTestWorld()->SpawnActor<AActor>();
	auto* First = NewObject<UAsyncTickTestComponent>(Owner);
	First->RegisterComponent();
	TArray<UAsyncTickTestComponent*> Peers;
	for (int32 Index = 0; Index < 48; ++Index)
	{
		auto* Peer = NewObject<UAsyncTickTestComponent>(Owner);
		Peer->SetAutoActivate(false);
		Peer->RegisterComponent();
		Peers.Add(Peer);
	}
	First->OnStep = [&](float)
	{
		if (First->Steps == 1)
		{
			for (auto* Peer : Peers)
			{
				Peer->Activate();
			}
		}
	};
	TickFrames(World, 6);
	TestTrue(TEXT("Initial listener started"), First->Steps > 1);
	for (auto* Peer : Peers)
	{
		TestEqual(TEXT("Added listeners start next step"), Peer->Steps, First->Steps - 1);
	}
	First->OnStep = [&](float)
	{
		for (auto* Peer : Peers)
		{
			Peer->Deactivate();
		}
		First->Deactivate();
	};
	const int32 Before = Peers[0]->Steps;
	TickFrames(World, 4);
	TestEqual(TEXT("Removed peers are skipped immediately"), Peers[0]->Steps, Before);
	Peers[0]->Activate();
	TickFrames(World, 5);
	TestTrue(TEXT("Last listener can restart after idle"), Peers[0]->Steps > Before);
	Peers[0]->Deactivate();
	Peers[0]->Activate();
	const int32 BeforeRestart = Peers[0]->Steps;
	TickFrames(World, 5);
	TestTrue(TEXT("Can re-register on the same frame"), Peers[0]->Steps > BeforeRestart);
	World.EndPlayInTestWorld();
	World.ForwardErrorMessages(this);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncTickWorldTest, "AsyncTickPhysics.Functional.WorldIsolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAsyncTickWorldTest::RunTest(const FString& Parameters)
{
	FTestWorldWrapper WorldA;
	FTestWorldWrapper WorldB;
	if (!WorldA.CreateTestWorld(EWorldType::Game) || !WorldA.BeginPlayInTestWorld() ||
		!WorldB.CreateTestWorld(EWorldType::Game) || !WorldB.BeginPlayInTestWorld())
	{
		WorldA.ForwardErrorMessages(this);
		WorldB.ForwardErrorMessages(this);
		return false;
	}
	AActor* OwnerA = WorldA.GetTestWorld()->SpawnActor<AActor>();
	auto* Listener = NewObject<UAsyncTickTestComponent>(OwnerA);
	Listener->RegisterComponent();
	auto* PawnB = WorldB.GetTestWorld()->SpawnActor<AAsyncTickTestPawn>();
	auto* BoxB = NewObject<UBoxComponent>(PawnB);
	PawnB->SetRootComponent(BoxB);
	BoxB->SetCollisionProfileName(TEXT("PhysicsActor"));
	BoxB->SetEnableGravity(false);
	BoxB->SetSimulatePhysics(true);
	BoxB->RegisterComponent();
	TickFrames(WorldB, 5);
	TestTrue(TEXT("Other world simulates"), BoxB->IsSimulatingPhysics() && PawnB->Steps > 0);
	const int32 Before = PawnB->Steps;
	Listener->OnStep = [BoxB](float)
	{
		FATP::ATP_SetLinearVelocity(BoxB, FVector(42., 0., 0.), false);
	};
	TickFrames(WorldA, 5);
	TestTrue(TEXT("First world simulates"), Listener->Steps > 0);
	TestEqual(TEXT("No dispatch to another world"), PawnB->Steps, Before);
	TickFrames(WorldB, 5);
	TestTrue(TEXT("No cross-solver write"), FATP::ATP_GetLinearVelocity(BoxB).IsNearlyZero());
	Listener->OnStep = nullptr;
	WorldB.EndPlayInTestWorld();
	WorldB.DestroyTestWorld(false);
	const int32 After = Listener->Steps;
	TickFrames(WorldA, 5);
	TestTrue(TEXT("Survives teardown of other world"), Listener->Steps > After);
	WorldA.EndPlayInTestWorld();
	WorldB.ForwardErrorMessages(this);
	WorldA.ForwardErrorMessages(this);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncTickEngineCompatibilityTest, "AsyncTickPhysics.Functional.EngineAsyncPhysicsTick",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAsyncTickEngineCompatibilityTest::RunTest(const FString& Parameters)
{
	FTestWorldWrapper World;
	if (!World.CreateTestWorld(EWorldType::Game))
	{
		World.ForwardErrorMessages(this);
		return false;
	}
	auto* Pawn = World.GetTestWorld()->SpawnActor<AAsyncTickEngineCompatibilityPawn>();
	if (!TestNotNull(TEXT("Compatibility pawn"), Pawn) || !World.BeginPlayInTestWorld())
	{
		World.ForwardErrorMessages(this);
		return false;
	}
	TickFrames(World, 10);
	TestTrue(TEXT("Plugin NativeAsyncTick remains active"), Pawn->PluginSteps > 0);
	TestTrue(TEXT("UE AsyncPhysicsTickActor remains active"), Pawn->EngineSteps > 0);
	TestTrue(TEXT("Both callbacks run on the game thread"), Pawn->bCallbacksOnGameThread);
	World.EndPlayInTestWorld();
	World.ForwardErrorMessages(this);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncTickContinuousForceTest, "AsyncTickPhysics.Functional.ContinuousForce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAsyncTickContinuousForceTest::RunTest(const FString& Parameters)
{
	FTestWorldWrapper World;
	if (!World.CreateTestWorld(EWorldType::Game))
	{
		World.ForwardErrorMessages(this);
		return false;
	}
	AActor* Owner = World.GetTestWorld()->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("Force test owner"), Owner))
	{
		return false;
	}
	auto MakeBox = [Owner](float Mass, float X, bool bSimulate)
	{
		UBoxComponent* Box = NewObject<UBoxComponent>(Owner);
		Box->InitBoxExtent(FVector(20.));
		Box->SetCollisionProfileName(TEXT("PhysicsActor"));
		Box->SetEnableGravity(false);
		Box->SetLinearDamping(0.f);
		Box->SetAngularDamping(0.f);
		Box->SetWorldLocation(FVector(X, 0., 0.));
		Box->SetSimulatePhysics(bSimulate);
		if (!Owner->GetRootComponent())
		{
			Owner->SetRootComponent(Box);
		}
		Box->RegisterComponent();
		if (bSimulate)
		{
			Box->SetMassOverrideInKg(NAME_None, Mass);
		}
		return Box;
	};
	UBoxComponent* Mass2 = MakeBox(2.f, 0.f, true);
	UBoxComponent* Mass4 = MakeBox(4.f, 120.f, true);
	UBoxComponent* AccelMass2 = MakeBox(2.f, 240.f, true);
	UBoxComponent* AccelMass4 = MakeBox(4.f, 360.f, true);
	UBoxComponent* Sleeper = MakeBox(2.f, 480.f, true);
	UBoxComponent* Kinematic = MakeBox(1.f, 600.f, false);
	auto* Probe = NewObject<UAsyncTickTestComponent>(Owner);
	Probe->RegisterComponent();
	TArray<FVector> PhysicsVelocities;
	PhysicsVelocities.SetNumZeroed(5);
	Probe->OnStep = [&](float)
	{
		// Read solver state from the synchronized callback. The game-thread body
		// mirror intentionally trails async physics and is unsuitable for assertions.
		PhysicsVelocities[0] = FATP::ATP_GetLinearVelocity(Mass2);
		PhysicsVelocities[1] = FATP::ATP_GetLinearVelocity(Mass4);
		PhysicsVelocities[2] = FATP::ATP_GetLinearVelocity(AccelMass2);
		PhysicsVelocities[3] = FATP::ATP_GetLinearVelocity(AccelMass4);
		PhysicsVelocities[4] = FATP::ATP_GetLinearVelocity(Sleeper);
	};
	if (!World.BeginPlayInTestWorld())
	{
		World.ForwardErrorMessages(this);
		return false;
	}
	TickFrames(World, 3);
	WaitForPhysics(World);
	for (UBoxComponent* Body : { Mass2, Mass4, AccelMass2, AccelMass4 })
	{
		FATP::ATP_SetLinearVelocity(Body, FVector(1., 0., 0.), false);
	}
	TickFrames(World, 2);
	WaitForPhysics(World);
	TestFalse(TEXT("Reject non-simulating bodies"), FATP::ATP_SetContinuousForce(Kinematic, FVector(120., 0., 0.)));
	const TArray<FVector> BaselineVelocities = PhysicsVelocities;
	TestTrue(TEXT("Queue force for a dynamic body"), FATP::ATP_SetContinuousForce(Mass2, FVector(120., 0., 0.)));
	TestTrue(TEXT("Queue force for a heavier body"), FATP::ATP_SetContinuousForce(Mass4, FVector(120., 0., 0.)));
	TestTrue(TEXT("Queue mass-independent acceleration"), FATP::ATP_SetContinuousForce(AccelMass2, FVector(120., 0., 0.), true));
	TestTrue(TEXT("Queue mass-independent acceleration on heavier body"), FATP::ATP_SetContinuousForce(AccelMass4, FVector(120., 0., 0.), true));
	Sleeper->PutRigidBodyToSleep();
	TickFrames(World, 2);
	WaitForPhysics(World);
	TestFalse(TEXT("Sleeper is asleep before force"), Sleeper->IsAnyRigidBodyAwake());
	const double SleeperVelocityBeforeForce = PhysicsVelocities[4].X;
	TFuture<bool> WorkerResult = Async(EAsyncExecution::Thread, [Mass2]
	{
		return FATP::ATP_SetContinuousForce(Mass2, FVector(10., 0., 0.));
	});
	TestFalse(TEXT("Reject calls from a worker thread"), WorkerResult.Get());
	TickFrames(World, 6);
	WaitForPhysics(World);
	const double VelocityMass2 = PhysicsVelocities[0].X - BaselineVelocities[0].X;
	const double VelocityMass4 = PhysicsVelocities[1].X - BaselineVelocities[1].X;
	const double AccelVelocityMass2 = PhysicsVelocities[2].X - BaselineVelocities[2].X;
	const double AccelVelocityMass4 = PhysicsVelocities[3].X - BaselineVelocities[3].X;
	AddInfo(FString::Printf(TEXT("ContinuousForce values: mass2=%.4f mass4=%.4f accel2=%.4f accel4=%.4f masses=%.4f/%.4f/%.4f/%.4f"),
		VelocityMass2, VelocityMass4, AccelVelocityMass2, AccelVelocityMass4,
		Mass2->GetMass(), Mass4->GetMass(), AccelMass2->GetMass(), AccelMass4->GetMass()));
	TestTrue(TEXT("Continuous force is applied"), VelocityMass2 > 1.);
	TestTrue(TEXT("Force scales with inverse mass"), FMath::IsNearlyEqual(VelocityMass2, VelocityMass4 * 2., .2));
	TestTrue(TEXT("Acceleration mode ignores mass"), FMath::IsNearlyEqual(AccelVelocityMass2, AccelVelocityMass4, .2));
	TestTrue(TEXT("Continuous force wakes a sleeping body"), FATP::ATP_SetContinuousForce(Sleeper, FVector(120., 0., 0.), true));
	TickFrames(World, 3);
	WaitForPhysics(World);
	AddInfo(FString::Printf(TEXT("ContinuousForce wake value: sleeper velocity=%.4f"), PhysicsVelocities[4].X));
	TestTrue(TEXT("Applied force wakes the body"), PhysicsVelocities[4].X > SleeperVelocityBeforeForce);
	TestTrue(TEXT("Woken body receives force"), PhysicsVelocities[4].X > 0.);
	const double BeforeMoreSteps = PhysicsVelocities[0].X;
	TickFrames(World, 4);
	WaitForPhysics(World);
	TestTrue(TEXT("Force persists without per-step game-thread updates"), PhysicsVelocities[0].X > BeforeMoreSteps + 1.);
	TestTrue(TEXT("Zero force stops the persistent force"), FATP::ATP_SetContinuousForce(Mass2, FVector::ZeroVector));
	TestTrue(TEXT("Zero force stops on heavier body"), FATP::ATP_SetContinuousForce(Mass4, FVector::ZeroVector));
	TestTrue(TEXT("Zero acceleration stops persistent acceleration"), FATP::ATP_SetContinuousForce(AccelMass2, FVector::ZeroVector, true));
	TestTrue(TEXT("Zero acceleration stops the heavier body"), FATP::ATP_SetContinuousForce(AccelMass4, FVector::ZeroVector, true));
	TestTrue(TEXT("Zero force stops sleeper"), FATP::ATP_SetContinuousForce(Sleeper, FVector::ZeroVector, true));
	TickFrames(World, 5);
	WaitForPhysics(World);
	const double StoppedVelocity = PhysicsVelocities[0].X;
	const double StoppedAccelerationVelocity = PhysicsVelocities[2].X;
	const double StoppedHeavyAccelerationVelocity = PhysicsVelocities[3].X;
	TickFrames(World, 4);
	WaitForPhysics(World);
	TestTrue(TEXT("Stopped force does not resume"), FMath::IsNearlyEqual(PhysicsVelocities[0].X, StoppedVelocity, .1));
	TestTrue(TEXT("Acceleration is stopped"), FMath::IsNearlyEqual(PhysicsVelocities[2].X, StoppedAccelerationVelocity, .2));
	TestTrue(TEXT("Heavy acceleration is stopped"), FMath::IsNearlyEqual(PhysicsVelocities[3].X, StoppedHeavyAccelerationVelocity, .2));
	TestTrue(TEXT("Continuous force can restart after the idle callback is released"),
		FATP::ATP_SetContinuousForce(Mass2, FVector(120., 0., 0.)));
	TickFrames(World, 4);
	WaitForPhysics(World);
	TestTrue(TEXT("Restarted continuous force is applied"), PhysicsVelocities[0].X > StoppedVelocity + 1.);
	TestTrue(TEXT("Restarted force can be cleared"), FATP::ATP_SetContinuousForce(Mass2, FVector::ZeroVector));
	TickFrames(World, 3);
	WaitForPhysics(World);
	World.EndPlayInTestWorld();
	World.ForwardErrorMessages(this);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncTickBodyTest, "AsyncTickPhysics.Functional.RigidBody",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAsyncTickBodyTest::RunTest(const FString& Parameters)
{
	FTestWorldWrapper World;
	if (!World.CreateTestWorld(EWorldType::Game))
	{
		World.ForwardErrorMessages(this);
		return false;
	}
	AActor* Owner = World.GetTestWorld()->SpawnActor<AActor>();
	UBoxComponent* Box = NewObject<UBoxComponent>(Owner);
	Owner->SetRootComponent(Box);
	Box->InitBoxExtent(FVector(20., 25., 30.));
	Box->SetCollisionProfileName(TEXT("PhysicsActor"));
	Box->SetEnableGravity(false);
	Box->SetLinearDamping(0.f);
	Box->SetAngularDamping(0.f);
	Box->SetSimulatePhysics(true);
	Box->RegisterComponent();
	Box->SetMassOverrideInKg(NAME_None, 2.f);
	Box->SetCenterOfMass(FVector(5., 0., 0.));
	auto* Probe = NewObject<UAsyncTickTestComponent>(Owner);
	Probe->RegisterComponent();
	if (!World.BeginPlayInTestWorld())
	{
		World.ForwardErrorMessages(this);
		return false;
	}
	TickFrames(World, 5);
	TestTrue(TEXT("Box simulates"), Box->IsSimulatingPhysics());
	TestTrue(TEXT("Mass override"), FMath::IsNearlyEqual(Box->GetMass(), 2.f));
	FATP::ATP_SetLinearVelocity(Box, FVector(3., 0., 0.), false);
	TestTrue(TEXT("Game thread velocity"), FATP::ATP_GetLinearVelocity(Box).Equals(FVector(3., 0., 0.), .001));
	TickFrames(World, 3);
	int32 Verified = 0;
	Probe->OnStep = [&](float DeltaTime)
	{
		if (Verified++)
		{
			return;
		}
		const FVector Location(16., 20., 45.);
		const FRotator Rotation(0., 90., 0.);
		FATP::ATP_SetWorldLocationAndRotation(Box, Location, Rotation);
		const FTransform Actual = FATP::ATP_GetTransform(Box);
		TestTrue(TEXT("Position uses body origin"), Actual.GetTranslation().Equals(Location, .001));
		TestTrue(TEXT("Rotation is in actor space"), Actual.GetRotation().Equals(Rotation.Quaternion(), .001));
		const FVector Center = FATP::ATP_GetCoMPosition(Box);
		TestTrue(TEXT("Rotated center of mass"), Center.Equals(Location + FVector(0., 5., 0.), .001));
		FATP::ATP_SetLinearVelocity(Box, FVector(9., 0., 0.), false);
		FATP::ATP_SetLinearVelocity(Box, FVector(1., 0., 0.), true);
		FATP::ATP_SetAngularVelocityInDegrees(Box, FVector(0., 0., 90.), false);
		FATP::ATP_SetAngularVelocityInRadians(Box, FVector(0., 0., UE_DOUBLE_HALF_PI), true);
		const FVector PointVelocity = FATP::ATP_GetLinearVelocityAtPoint(Box, Center + FVector(2., 0., 0.));
		TestTrue(TEXT("Point velocity uses omega cross radius"), PointVelocity.Equals(FVector(10., 2. * UE_DOUBLE_PI, 0.), .001));
		FATP::ATP_SetWorldLocation(Box, FVector(50., 0., 0.));
		FATP::ATP_SetWorldRotation(Box, FRotator::ZeroRotator);
		TestTrue(TEXT("Independent pose setters"), FATP::ATP_GetTransform(Box).Equals(FTransform(FVector(50., 0., 0.)), .001));
		FATP::ATP_SetAngularVelocityInRadians(Box, FVector::ZeroVector, false);
		FATP::ATP_AddImpulse(Box, FVector(6., 0., 0.), false);
		FATP::ATP_AddImpulse(Box, FVector(4., 0., 0.), true);
		FATP::ATP_AddAngularImpulseInDegrees(Box, FVector(0., 0., 90.), true);
		FATP::ATP_AddAngularImpulseInRadians(Box, FVector(0., 0., 1.), true);
	};
	TickFrames(World, 6);
	TestTrue(TEXT("Physics callback ran"), Verified > 0);
	TestTrue(TEXT("Mass and delta-V impulses accumulate"), FATP::ATP_GetLinearVelocity(Box).Equals(FVector(17., 0., 0.), .01));
	TestTrue(TEXT("Angular impulses accumulate"), FATP::ATP_GetAngularVelocity(Box).Equals(FVector(0., 0., UE_DOUBLE_HALF_PI + 1.), .01));
	Probe->OnStep = nullptr;
	Box->PutRigidBodyToSleep();
	TickFrames(World, 4);
	TestFalse(TEXT("Body asleep before force"), Box->IsAnyRigidBodyAwake());
	Probe->OnStep = [Box](float)
	{
		FATP::ATP_AddForce(Box, FVector::ZeroVector, false);
		FATP::ATP_AddAngularImpulseInRadians(Box, FVector::ZeroVector, false);
	};
	TickFrames(World, 4);
	TestFalse(TEXT("Zero input keeps the body asleep"), Box->IsAnyRigidBodyAwake());
	int32 StepsWithForce = 0;
	double ExpectedVelocity = 0.;
	Probe->OnStep = [&](float DeltaTime)
	{
		if (StepsWithForce++ == 0)
		{
			ExpectedVelocity = 120. * DeltaTime;
			FATP::ATP_AddForce(Box, FVector(120., 0., 0.), true);
		}
	};
	TickFrames(World, 5);
	TestTrue(TEXT("Non-zero force wakes the body"), Box->IsAnyRigidBodyAwake());
	TestTrue(TEXT("Acceleration ignores mass"), FMath::IsNearlyEqual(FATP::ATP_GetLinearVelocity(Box).X, ExpectedVelocity, .01));
	StepsWithForce = 0;
	Probe->OnStep = [&](float DeltaTime)
	{
		if (StepsWithForce++ == 0)
		{
			FATP::ATP_SetLinearVelocity(Box, FVector::ZeroVector, false);
			FATP::ATP_SetAngularVelocityInRadians(Box, FVector::ZeroVector, false);
			const FVector Point = FATP::ATP_GetCoMPosition(Box) + FVector(10., 0., 0.);
			FATP::ATP_AddImpulseAtPosition(Box, Point, FVector(0., 20., 0.));
			FATP::ATP_AddForceAtPosition(Box, Point, FVector(0., 60., 0.));
			FATP::ATP_AddTorque(Box, FVector(0., 0., 1.), true);
			ExpectedVelocity = 10. + 30. * DeltaTime;
		}
	};
	TickFrames(World, 5);
	TestTrue(TEXT("Off-center impulse and force combine"), FMath::IsNearlyEqual(FATP::ATP_GetLinearVelocity(Box).Y, ExpectedVelocity, .01));
	TestTrue(TEXT("Positive moment about Z"), FATP::ATP_GetAngularVelocity(Box).Z > .1);
	World.EndPlayInTestWorld();
	World.ForwardErrorMessages(this);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncTickInvalidTest, "AsyncTickPhysics.Functional.InvalidInputs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAsyncTickInvalidTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Null transform"), FATP::ATP_GetTransform(nullptr).Equals(FTransform::Identity));
	TestTrue(TEXT("Null body"), FATP::ATP_GetCoMPosition(nullptr).IsZero());
	auto* Box = NewObject<UBoxComponent>();
	const FVector Location(10., 20., 30.);
	FATP::ATP_SetWorldLocation(Box, Location);
	TestTrue(TEXT("Unregistered transform fallback"), FATP::ATP_GetTransform(Box).GetLocation().Equals(Location));
	TestTrue(TEXT("Missing body"), FATP::ATP_GetLinearVelocityAtPoint(Box, Location).IsZero());
	TestFalse(TEXT("Continuous force rejects an uninitialized body"), FATP::ATP_SetContinuousForce(Box, FVector::UpVector));
	FATP::ATP_AddForce(nullptr, FVector::UpVector, false);
	FATP::ATP_AddTorque(Box, FVector::UpVector, true);
	FATP::ATP_AddImpulseAtPosition(Box, Location, FVector::UpVector);
	FATP::ATP_AddForceAtPosition(Box, Location, FVector::UpVector);
	FVector Invalid = Location;
	Invalid.X = std::numeric_limits<double>::infinity();
	FATP::ATP_SetWorldLocation(Box, Invalid);
	TestTrue(TEXT("Non-finite input rejected"), Box->GetComponentLocation().Equals(Location));
	return true;
}

#endif

