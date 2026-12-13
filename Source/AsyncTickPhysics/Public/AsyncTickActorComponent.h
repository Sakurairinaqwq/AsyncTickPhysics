#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "AsyncTickActorComponent.generated.h"

UCLASS(BlueprintType, Blueprintable, ClassGroup=(Physics), meta=(BlueprintSpawnableComponent))
class ASYNCTICKPHYSICS_API UAsyncTickActorComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UAsyncTickActorComponent();

	/** Called once per simulation step. Keep this short as the solver waits for it. */
	UFUNCTION(BlueprintImplementableEvent, Category = "AsyncTick")
	void AsyncTick(float DeltaTime);

	/** Override in C++. Call Super to forward to the AsyncTick Blueprint event. */
	virtual void NativeAsyncTick(float DeltaTime);
	void DispatchAsyncTick(float DeltaTime, float SimTime);
	virtual void BeginPlay() override;
	virtual void Activate(bool bReset = false) override;
	virtual void Deactivate() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void OnRep_IsActive() override;

protected:
	virtual void OnRegister() override;
	virtual void OnUnregister() override;

private:
	friend class UAsyncTickWorldSubsystem;
	void RefreshRegistration();

	int32 AsyncTickIndex = INDEX_NONE;
	bool bHasAsyncTickEvent = false;
	bool bHasEngineAsyncTickEvent = false;
	bool bWantsAsyncTick = false;
};

