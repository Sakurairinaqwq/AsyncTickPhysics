#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "AsyncTickWorldSubsystem.generated.h"

class AAsyncTickPawn;
class UAsyncTickActorComponent;
class FAsyncTickStep;
class FAsyncTickForces;
struct FBodyInstance;
namespace Chaos { class FPhysicsSolverBase; }

/** One synchronized Chaos callback per participating world, created on first use. */
UCLASS()
class UAsyncTickWorldSubsystem final : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	template <typename T> static void Register(T* Listener);
	template <typename T> static void Unregister(T* Listener);
	bool SetContinuousForce(FBodyInstance& Body, const FVector& Force, bool bAccelChange);

	virtual void Deinitialize() override;
	virtual void OnWorldEndPlay(UWorld& World) override;

private:
	friend class FAsyncTickStep;
	virtual bool DoesSupportWorldType(EWorldType::Type Type) const override;
	bool EnsureCallback();
	void ReleaseCallback();
	void ReleaseIfIdle();
	void ScheduleContinuousForceReleaseIfIdle();
	void ReleaseContinuousForcesIfIdle();
	void Dispatch(float DeltaTime, float SimTime);
	void Shutdown();

	TArray<TWeakObjectPtr<AAsyncTickPawn>>& ListFor(AAsyncTickPawn*) { return Pawns; }
	TArray<TWeakObjectPtr<UAsyncTickActorComponent>>& ListFor(UAsyncTickActorComponent*) { return Components; }
	template <typename T> static void RemoveAt(TArray<TWeakObjectPtr<T>>& List, int32 Index);
	template <typename T> static void Compact(TArray<TWeakObjectPtr<T>>& List);

	TArray<TWeakObjectPtr<AAsyncTickPawn>> Pawns;
	TArray<TWeakObjectPtr<UAsyncTickActorComponent>> Components;
	FAsyncTickStep* Callback = nullptr;
	FAsyncTickForces* Forces = nullptr;
	Chaos::FPhysicsSolverBase* RegisteredSolver = nullptr;
	bool bDispatching = false;
	bool bNeedsCompaction = false;
	bool bContinuousForceReleaseScheduled = false;
};

