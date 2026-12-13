#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "AsyncTickPawn.generated.h"

UCLASS(BlueprintType, Blueprintable)
class ASYNCTICKPHYSICS_API AAsyncTickPawn : public APawn
{
	GENERATED_BODY()

public:
	/** Enable or suspend the plugin event independently of the regular game tick. */
	UFUNCTION(BlueprintCallable, Category = "AsyncTick")
	void SetAsyncTickEnabled(bool bEnabled);

	/** Called once per simulation step. Keep this short as the solver waits for it. */
	UFUNCTION(BlueprintImplementableEvent, Category = "AsyncTick")
	void AsyncTick(float DeltaTime);

	/** Override in C++. Call Super to forward to the AsyncTick Blueprint event. */
	virtual void NativeAsyncTick(float DeltaTime);
	void DispatchAsyncTick(float DeltaTime, float SimTime);
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	friend class UAsyncTickWorldSubsystem;
	void RefreshRegistration();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "AsyncTick", meta=(AllowPrivateAccess="true"))
	bool bAsyncTickEnabled = true;

	int32 AsyncTickIndex = INDEX_NONE;
	bool bHasAsyncTickEvent = false;
	bool bHasEngineAsyncTickEvent = false;
	bool bWantsAsyncTick = false;
};

