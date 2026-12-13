#include "AsyncTickWorldSubsystem.h"

#include "AsyncTickActorComponent.h"
#include "AsyncTickContext.h"
#include "AsyncTickForces.h"
#include "AsyncTickPawn.h"
#include "Chaos/SimCallbackObject.h"
#include "Engine/World.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "TimerManager.h"

// RunOnFrozenGameThread grants synchronized access to the solver and UObjects.
// There is no producer array, async UObject access, or per-listener input copy.
class FAsyncTickStep final : public Chaos::TSimCallbackObject<Chaos::FSimCallbackNoInput, Chaos::FSimCallbackNoOutput,
	Chaos::ESimCallbackOptions::Presimulate | Chaos::ESimCallbackOptions::RunOnFrozenGameThread>
{
public:
	explicit FAsyncTickStep(UAsyncTickWorldSubsystem* InOwner) : Owner(InOwner) {}
	virtual FName GetFNameForStatId() const override
	{
		static const FName Name(TEXT("AsyncTickPhysics.Events"));
		return Name;
	}

private:
	virtual void OnPreSimulate_Internal() override
	{
		const float DeltaTime = static_cast<float>(GetDeltaTime_Internal());
		if (!IsInGameThread() || DeltaTime <= 0.f)
		{
			return;
		}
		UAsyncTickWorldSubsystem* System = Owner.Get();
		if (System && System->Callback == this && !System->bDispatching)
		{
			TGuardValue<Chaos::FPhysicsSolverBase*> Scope(AsyncTickPhysics::ActiveSolver, GetSolver());
			System->Dispatch(DeltaTime, static_cast<float>(GetSimTime_Internal()));
		}
	}

	TWeakObjectPtr<UAsyncTickWorldSubsystem> Owner;
};

bool UAsyncTickWorldSubsystem::DoesSupportWorldType(EWorldType::Type Type) const
{
	return Type == EWorldType::Game || Type == EWorldType::PIE || Type == EWorldType::GamePreview;
}

bool UAsyncTickWorldSubsystem::EnsureCallback()
{
	if (!Callback)
	{
		FPhysScene* Scene = GetWorld()->GetPhysicsScene();
		auto* Solver = Scene ? Scene->GetSolver() : nullptr;
		if (!Solver || Solver->IsShuttingDown())
		{
			return false;
		}
		if (RegisteredSolver && RegisteredSolver != Solver)
		{
			return false;
		}
		RegisteredSolver = Solver;
		Callback = Solver->CreateAndRegisterSimCallbackObject_External<FAsyncTickStep>(this);
		if (!Callback)
		{
			if (!Forces)
			{
				RegisteredSolver = nullptr;
			}
			return false;
		}
	}
	return Callback != nullptr;
}

template <typename T>
void UAsyncTickWorldSubsystem::Register(T* Listener)
{
	if (!IsValid(Listener) || Listener->AsyncTickIndex != INDEX_NONE)
	{
		return;
	}
	UWorld* World = Listener->GetWorld();
	auto* System = World ? World->GetSubsystem<UAsyncTickWorldSubsystem>() : nullptr;
	if (System && !World->bIsTearingDown && System->EnsureCallback())
	{
		Listener->AsyncTickIndex = System->ListFor(Listener).Add(Listener);
	}
}

template <typename T>
void UAsyncTickWorldSubsystem::Unregister(T* Listener)
{
	if (!Listener)
	{
		return;
	}
	const int32 Index = Listener->AsyncTickIndex;
	if (Index == INDEX_NONE)
	{
		return;
	}
	Listener->AsyncTickIndex = INDEX_NONE;
	UWorld* World = Listener->GetWorld();
	auto* System = World ? World->GetSubsystem<UAsyncTickWorldSubsystem>() : nullptr;
	if (!System)
	{
		return;
	}
	auto& List = System->ListFor(Listener);
	if (!List.IsValidIndex(Index) || List[Index].Get(/*bEvenIfPendingKill=*/true) != Listener)
	{
		return;
	}
	if (System->bDispatching)
	{
		// Removal takes effect now, even for a listener that hasn't run yet.
		List[Index].Reset();
		System->bNeedsCompaction = true;
	}
	else
	{
		RemoveAt(List, Index);
		System->ReleaseIfIdle();
	}
}

template void UAsyncTickWorldSubsystem::Register(AAsyncTickPawn*);
template void UAsyncTickWorldSubsystem::Register(UAsyncTickActorComponent*);
template void UAsyncTickWorldSubsystem::Unregister(AAsyncTickPawn*);
template void UAsyncTickWorldSubsystem::Unregister(UAsyncTickActorComponent*);

template <typename T>
void UAsyncTickWorldSubsystem::RemoveAt(TArray<TWeakObjectPtr<T>>& List, int32 Index)
{
	List.RemoveAtSwap(Index, 1, EAllowShrinking::No);
	if (Index < List.Num())
	{
		if (T* Moved = List[Index].Get())
		{
			Moved->AsyncTickIndex = Index;
		}
	}
}

template <typename T>
void UAsyncTickWorldSubsystem::Compact(TArray<TWeakObjectPtr<T>>& List)
{
	for (int32 Index = List.Num() - 1; Index >= 0; --Index)
	{
		if (!List[Index].IsValid())
		{
			RemoveAt(List, Index);
		}
	}
}

void UAsyncTickWorldSubsystem::Dispatch(float DeltaTime, float SimTime)
{
	// A callback may reallocate either array. Capture both counts up front so new
	// entries first participate in the next positive simulation step.
	TGuardValue<bool> DispatchScope(bDispatching, true);
	const int32 NumPawns = Pawns.Num();
	const int32 NumComponents = Components.Num();
	for (int32 Index = 0; Index < NumPawns && Callback; ++Index)
	{
		if (AAsyncTickPawn* Pawn = Pawns[Index].Get())
		{
			if (Pawn->HasActorBegunPlay() && !Pawn->IsActorBeingDestroyed())
			{
				Pawn->DispatchAsyncTick(DeltaTime, SimTime);
			}
		}
		else
		{
			bNeedsCompaction = true;
		}
	}
	for (int32 Index = 0; Index < NumComponents && Callback; ++Index)
	{
		if (UAsyncTickActorComponent* Component = Components[Index].Get())
		{
			if (Component->HasBegunPlay() && Component->IsRegistered() && Component->IsActive() && !Component->IsBeingDestroyed())
			{
				Component->DispatchAsyncTick(DeltaTime, SimTime);
			}
		}
		else
		{
			bNeedsCompaction = true;
		}
	}
	if (bNeedsCompaction)
	{
		Compact(Pawns);
		Compact(Components);
		bNeedsCompaction = false;
		if (Callback && Pawns.IsEmpty() && Components.IsEmpty())
		{
			// External unregister must run after this callback has returned.
			GetWorld()->GetTimerManager().SetTimerForNextTick(this, &UAsyncTickWorldSubsystem::ReleaseIfIdle);
		}
	}
}

void UAsyncTickWorldSubsystem::ReleaseIfIdle()
{
	if (Pawns.IsEmpty() && Components.IsEmpty())
	{
		ReleaseCallback();
	}
}

void UAsyncTickWorldSubsystem::ReleaseCallback()
{
	if (!Callback)
	{
		return;
	}
	FAsyncTickStep* OldCallback = Callback;
	Callback = nullptr;
	if (FPhysScene* Scene = GetWorld()->GetPhysicsScene())
	{
		if (auto* Solver = Scene->GetSolver(); Solver && Solver == RegisteredSolver && !Solver->IsShuttingDown())
		{
			Solver->UnregisterAndFreeSimCallbackObject_External(OldCallback);
		}
	}
	if (!Forces)
	{
		RegisteredSolver = nullptr;
	}
}

void UAsyncTickWorldSubsystem::Shutdown()
{
	bContinuousForceReleaseScheduled = false;
	ReleaseCallback();
	if (Forces)
	{
		FPhysScene* Scene = GetWorld()->GetPhysicsScene();
		auto* Solver = Scene ? Scene->GetSolver() : nullptr;
		if (Solver && Solver == RegisteredSolver && !Solver->IsShuttingDown())
		{
			Solver->UnregisterAndFreeSimCallbackObject_External(Forces);
		}
		Forces = nullptr;
		RegisteredSolver = nullptr;
	}
	for (const auto& WeakPawn : Pawns)
	{
		if (auto* Pawn = WeakPawn.Get())
		{
			Pawn->AsyncTickIndex = INDEX_NONE;
		}
	}
	for (const auto& WeakComponent : Components)
	{
		if (auto* Component = WeakComponent.Get())
		{
			Component->AsyncTickIndex = INDEX_NONE;
		}
	}
	Pawns.Reset();
	Components.Reset();
	bNeedsCompaction = false;
}

void UAsyncTickWorldSubsystem::OnWorldEndPlay(UWorld& World)
{
	Shutdown();
	Super::OnWorldEndPlay(World);
}

void UAsyncTickWorldSubsystem::Deinitialize()
{
	Shutdown();
	Super::Deinitialize();
}
