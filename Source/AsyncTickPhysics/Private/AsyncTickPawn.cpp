#include "AsyncTickPawn.h"
#include "AsyncTickContext.h"
#include "AsyncTickWorldSubsystem.h"

void AAsyncTickPawn::BeginPlay()
{
	Super::BeginPlay();
	const UClass* Class = GetClass();
	bHasAsyncTickEvent = Class->IsFunctionImplementedInScript(GET_FUNCTION_NAME_CHECKED(AAsyncTickPawn, AsyncTick));
	bHasEngineAsyncTickEvent = Class->IsFunctionImplementedInScript(GET_FUNCTION_NAME_CHECKED(AActor, ReceiveAsyncPhysicsTick));
	bWantsAsyncTick = bHasAsyncTickEvent || (bHasEngineAsyncTickEvent && !bAsyncPhysicsTickEnabled) ||
		AsyncTickPhysics::HasNativeSubclass(Class, StaticClass());
	RefreshRegistration();
}

void AAsyncTickPawn::DispatchAsyncTick(float DeltaTime, float SimTime)
{
	NativeAsyncTick(DeltaTime);
	if (bHasEngineAsyncTickEvent && bAsyncTickEnabled && !bAsyncPhysicsTickEnabled &&
		HasActorBegunPlay() && !IsActorBeingDestroyed())
	{
		ReceiveAsyncPhysicsTick(DeltaTime, SimTime);
	}
}

void AAsyncTickPawn::SetAsyncTickEnabled(bool bEnabled)
{
	bAsyncTickEnabled = bEnabled;
	RefreshRegistration();
}

void AAsyncTickPawn::RefreshRegistration()
{
	if (bWantsAsyncTick && bAsyncTickEnabled && !IsActorBeingDestroyed())
	{
		UAsyncTickWorldSubsystem::Register(this);
	}
	else
	{
		UAsyncTickWorldSubsystem::Unregister(this);
	}
}

void AAsyncTickPawn::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	bWantsAsyncTick = false;
	UAsyncTickWorldSubsystem::Unregister(this);
	Super::EndPlay(EndPlayReason);
}

void AAsyncTickPawn::NativeAsyncTick(float DeltaTime)
{
	if (bHasAsyncTickEvent)
	{
		AsyncTick(DeltaTime);
	}
}
