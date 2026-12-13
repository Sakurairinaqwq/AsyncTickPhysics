#include "AsyncTickActorComponent.h"
#include "AsyncTickContext.h"
#include "AsyncTickWorldSubsystem.h"

UAsyncTickActorComponent::UAsyncTickActorComponent()
{
	bAutoActivate = true;
}

void UAsyncTickActorComponent::BeginPlay()
{
	Super::BeginPlay();
	const UClass* Class = GetClass();
	bHasAsyncTickEvent = Class->IsFunctionImplementedInScript(GET_FUNCTION_NAME_CHECKED(UAsyncTickActorComponent, AsyncTick));
	bHasEngineAsyncTickEvent = Class->IsFunctionImplementedInScript(GET_FUNCTION_NAME_CHECKED(UActorComponent, ReceiveAsyncPhysicsTick));
	bWantsAsyncTick = bHasAsyncTickEvent || AsyncTickPhysics::HasNativeSubclass(Class, StaticClass());
	RefreshRegistration();
	if (bHasEngineAsyncTickEvent)
	{
		// There is no public getter for this flag. Enabling is idempotent and ensures
		// Blueprint ReceiveAsyncPhysicsTick is owned by the engine's single tick path.
		SetAsyncPhysicsTickEnabled(true);
	}
}

void UAsyncTickActorComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	bWantsAsyncTick = false;
	UAsyncTickWorldSubsystem::Unregister(this);
	Super::EndPlay(EndPlayReason);
}

void UAsyncTickActorComponent::Activate(bool bReset)
{
	Super::Activate(bReset);
	RefreshRegistration();
}

void UAsyncTickActorComponent::Deactivate()
{
	Super::Deactivate();
	RefreshRegistration();
}

void UAsyncTickActorComponent::OnRep_IsActive()
{
	Super::OnRep_IsActive();
	RefreshRegistration();
}

void UAsyncTickActorComponent::OnRegister()
{
	Super::OnRegister();
	RefreshRegistration();
}

void UAsyncTickActorComponent::OnUnregister()
{
	UAsyncTickWorldSubsystem::Unregister(this);
	Super::OnUnregister();
}

void UAsyncTickActorComponent::RefreshRegistration()
{
	if (bWantsAsyncTick && HasBegunPlay() && IsActive() && IsRegistered() && !IsBeingDestroyed())
	{
		UAsyncTickWorldSubsystem::Register(this);
	}
	else
	{
		UAsyncTickWorldSubsystem::Unregister(this);
	}
}

void UAsyncTickActorComponent::NativeAsyncTick(float DeltaTime)
{
	if (bHasAsyncTickEvent)
	{
		AsyncTick(DeltaTime);
	}
}

void UAsyncTickActorComponent::DispatchAsyncTick(float DeltaTime, float SimTime)
{
	NativeAsyncTick(DeltaTime);
}
