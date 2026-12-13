#include "AsyncTickForces.h"

#include "AsyncTickWorldSubsystem.h"
#include "Engine/World.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Physics/PhysicsInterfaceCore.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"

bool UAsyncTickWorldSubsystem::SetContinuousForce(FBodyInstance& Body, const FVector& Force, bool bAccelChange)
{
	UWorld* World = GetWorld();
	FPhysScene* Scene = World->GetPhysicsScene();
	auto* Solver = Scene ? Scene->GetSolver() : nullptr;
	const FPhysicsActorHandle Proxy = Body.GetPhysicsActor();
	if (World->bIsTearingDown || !Solver || Solver->IsShuttingDown() || (RegisteredSolver && RegisteredSolver != Solver) ||
		!Proxy || Proxy->GetSolverBase() != Solver || Proxy->GetMarkedDeleted())
	{
		return false;
	}
	if (!Forces)
	{
		if (Force.IsZero())
		{
			return true;
		}
		RegisteredSolver = Solver;
		Forces = Solver->CreateAndRegisterSimCallbackObject_External<FAsyncTickForces>();
		if (!Forces)
		{
			if (!Callback)
			{
				RegisteredSolver = nullptr;
			}
			return false;
		}
	}
	if (!Forces)
	{
		return false;
	}
	const bool bQueued = Forces->SetForce_External(Proxy, Force, bAccelChange);
	if (!bQueued || (Force.IsZero() && !Forces->HasActiveForces_External()))
	{
		ScheduleContinuousForceReleaseIfIdle();
	}
	return bQueued;
}

void UAsyncTickWorldSubsystem::ScheduleContinuousForceReleaseIfIdle()
{
	if (Forces && !Forces->HasActiveForces_External() && !bContinuousForceReleaseScheduled && GetWorld())
	{
		bContinuousForceReleaseScheduled = true;
		GetWorld()->GetTimerManager().SetTimerForNextTick(this, &UAsyncTickWorldSubsystem::ReleaseContinuousForcesIfIdle);
	}
}

void UAsyncTickWorldSubsystem::ReleaseContinuousForcesIfIdle()
{
	bContinuousForceReleaseScheduled = false;
	if (!Forces || Forces->HasActiveForces_External())
	{
		return;
	}

	FAsyncTickForces* OldForces = Forces;
	Forces = nullptr;
	if (UWorld* World = GetWorld())
	{
		FPhysScene* Scene = World->GetPhysicsScene();
		auto* Solver = Scene ? Scene->GetSolver() : nullptr;
		if (Solver && Solver == RegisteredSolver && !Solver->IsShuttingDown())
		{
			Solver->UnregisterAndFreeSimCallbackObject_External(OldForces);
		}
	}
	if (!Callback)
	{
		RegisteredSolver = nullptr;
	}
}

FName FAsyncTickForces::GetFNameForStatId() const
{
	static const FName Name(TEXT("AsyncTickPhysics.ContinuousForces"));
	return Name;
}

bool FAsyncTickForces::SetForce_External(Chaos::FSingleParticlePhysicsProxy* Proxy, const FVector& Force, bool bAccelChange)
{
	Chaos::FUniqueIdx Id;
	FPhysicsCommand::ExecuteRead(Proxy, [&Id](const FPhysicsActorHandle& Actor)
	{
		Id = Actor->GetGameThreadAPI().UniqueIdx();
	});
	if (!Id.IsValid())
	{
		return false;
	}
	if (auto* Input = GetProducerInputData_External())
	{
		Input->Changes.Add(Id, FAsyncTickForce{Force, bAccelChange, Proxy->GetSyncTimestamp()});
		Input->Revision = ++NextRevision_External;
		if (Force.IsZero())
		{
			ActiveForceIds_External.Remove(Id);
		}
		else
		{
			ActiveForceIds_External.Add(Id);
		}
		return true;
	}
	return false;
}

void FAsyncTickForces::OnPreSimulate_Internal()
{
	// Chaos may reuse one input for many steps. Process only edits and continue
	// applying the resulting forces even on steps without a new input.
	const auto* Input = GetConsumerInput_Internal();
	if (Input && Input->Revision != LastRevision_Internal)
	{
		LastRevision_Internal = Input->Revision;
		for (const auto& Change : Input->Changes)
		{
			if (Change.Value.Vector.IsZero())
			{
				ActiveForces_Internal.Remove(Change.Key);
			}
			else
			{
				ActiveForces_Internal.Add(Change.Key, Change.Value);
			}
		}
	}
	if (GetDeltaTime_Internal() <= 0. || ActiveForces_Internal.IsEmpty())
	{
		return;
	}
	auto* RigidSolver = static_cast<Chaos::FPBDRigidsSolver*>(GetSolver());
	for (auto It = ActiveForces_Internal.CreateIterator(); It; ++It)
	{
		auto* Proxy = RigidSolver->GetParticleProxy_PT(It.Key());
		const FAsyncTickForce& Force = It.Value();
		if (!Proxy || Proxy->GetSyncTimestamp() != Force.Identity)
		{
			It.RemoveCurrent();
			continue;
		}
		if (auto* Body = Proxy->GetPhysicsThreadAPI())
		{
			Body->AddForce(Force.bAccelChange ? Force.Vector * Body->M() : Force.Vector,
				Body->ObjectState() == Chaos::EObjectStateType::Sleeping);
		}
	}
}

void FAsyncTickForces::OnParticleUnregistered_Internal(TArray<TTuple<Chaos::FUniqueIdx, Chaos::FSingleParticlePhysicsProxy*>>& Proxies)
{
	for (const auto& Entry : Proxies)
	{
		ActiveForces_Internal.Remove(Entry.Get<0>());
	}
}

