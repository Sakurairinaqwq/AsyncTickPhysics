#pragma once

#include "CoreMinimal.h"
#include "AsyncTickActorComponent.h"
#include "AsyncTickPawn.h"
#include "AsyncTickTestObjects.generated.h"

UCLASS(Transient, NotBlueprintable)
class UAsyncTickTestComponent : public UAsyncTickActorComponent
{
	GENERATED_BODY()

public:
	int32 Steps = 0;
	TFunction<void(float)> OnStep;

	virtual void NativeAsyncTick(float DeltaTime) override
	{
		++Steps;
		if (OnStep)
		{
			OnStep(DeltaTime);
		}
	}
};

UCLASS(Transient, NotBlueprintable)
class AAsyncTickTestPawn : public AAsyncTickPawn
{
	GENERATED_BODY()

public:
	int32 Steps = 0;
	virtual void NativeAsyncTick(float DeltaTime) override { ++Steps; }
};

UCLASS(Transient, NotBlueprintable)
class AAsyncTickEngineCompatibilityPawn : public AAsyncTickPawn
{
	GENERATED_BODY()

public:
	AAsyncTickEngineCompatibilityPawn()
	{
		bAsyncPhysicsTickEnabled = true;
	}

	int32 PluginSteps = 0;
	int32 EngineSteps = 0;
	bool bCallbacksOnGameThread = true;

	virtual void NativeAsyncTick(float DeltaTime) override
	{
		++PluginSteps;
		bCallbacksOnGameThread &= IsInGameThread();
	}

	virtual void AsyncPhysicsTickActor(float DeltaTime, float SimTime) override
	{
		++EngineSteps;
		bCallbacksOnGameThread &= IsInGameThread();
	}
};
