#include "AsyncTickFunctions.h"

#include "AsyncTickContext.h"
#include "AsyncTickWorldSubsystem.h"
#include "Chaos/Particle/ParticleUtilities.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"

namespace AsyncTickPhysics
{
	// Resolve once per operation. Never keep a proxy across component re-registration,
	// welding, or a new solver step. A missing internal body must not fall back to a
	// game-thread write during the step (that would apply it at a different time).
	struct FBodyAccess
	{
		Chaos::FRigidBodyHandle_Internal* Internal = nullptr;
		FBodyInstance* External = nullptr;

		explicit FBodyAccess(UPrimitiveComponent* Component, FName Bone = NAME_None)
		{
			if (!IsInGameThread() || !IsValid(Component) || !Component->IsPhysicsStateCreated() ||
				Component->IsBeingDestroyed() || Component->IsAsyncCreatePhysicsStateRunning() || Component->IsAsyncDestroyPhysicsStateRunning())
			{
				return;
			}
			FBodyInstance* Body = Component->GetBodyInstance(Bone);
			if (!Body)
			{
				return;
			}
			if (ActiveSolver)
			{
				const FPhysicsActorHandle Proxy = Body->GetPhysicsActor();
				if (Proxy && !Proxy->GetMarkedDeleted() && Proxy->GetSolverBase() == ActiveSolver)
				{
					Internal = Proxy->GetPhysicsThreadAPI();
				}
			}
			else if (Body->IsValidBodyInstance())
			{
				External = Body;
			}
		}
	};

	// Chaos checks the particle type on write. Request a state transition only for
	// sleeping bodies. Waking an already dynamic body adds unnecessary solver work.
	static bool NeedsWake(const Chaos::FRigidBodyHandle_Internal& Body)
	{
		return Body.ObjectState() == Chaos::EObjectStateType::Sleeping;
	}

	static void AccumulateLinearImpulse(Chaos::FRigidBodyHandle_Internal& Body, const FVector& Impulse, bool bVelChange)
	{
		const FVector DeltaV = bVelChange ? Impulse : Impulse * Body.InvM();
		Body.SetLinearImpulse(Body.LinearImpulseVelocity() + DeltaV, /*bIsVelocity=*/true, NeedsWake(Body));
	}

	static void AccumulateAngularImpulse(Chaos::FRigidBodyHandle_Internal& Body, const FVector& Impulse, bool bVelChange)
	{
		// Chaos stores the pending delta in velocity space. Avoid converting the old
		// delta to momentum and back through two world-space inertia matrices.
		const FVector DeltaW = bVelChange ? Impulse : Chaos::FParticleUtilitiesXR::GetWorldInvInertia(&Body) * Impulse;
		Body.SetAngularImpulse(Body.AngularImpulseVelocity() + DeltaW, /*bIsVelocity=*/true, NeedsWake(Body));
	}
}

using AsyncTickPhysics::FBodyAccess;

bool UAsyncTickFunctions::ATP_SetContinuousForce(UPrimitiveComponent* Component, FVector Force, bool bAccelChange, FName BoneName)
{
	if (!IsInGameThread() || AsyncTickPhysics::ActiveSolver || Force.ContainsNaN() || !IsValid(Component))
	{
		return false;
	}
	const FBodyAccess Body(Component, BoneName);
	if (!Body.External || !Body.External->IsInstanceSimulatingPhysics())
	{
		return false;
	}
	auto* System = UWorld::GetSubsystem<UAsyncTickWorldSubsystem>(Component->GetWorld());
	return System && System->SetContinuousForce(*Body.External, Force, bAccelChange);
}

void UAsyncTickFunctions::ATP_AddForce(UPrimitiveComponent* Component, FVector Force, bool bAccelChange, FName BoneName)
{
	if (Force.IsZero() || Force.ContainsNaN())
	{
		return;
	}
	const FBodyAccess Body(Component, BoneName);
	if (auto* Handle = Body.Internal)
	{
		Handle->AddForce(bAccelChange ? Force * Handle->M() : Force, AsyncTickPhysics::NeedsWake(*Handle));
	}
	else if (Body.External)
	{
		Body.External->AddForce(Force, /*bAllowSubstepping=*/true, bAccelChange);
	}
}

void UAsyncTickFunctions::ATP_AddForceAtPosition(UPrimitiveComponent* Component, FVector Position, FVector Force, FName BoneName)
{
	if (Force.IsZero() || Force.ContainsNaN() || Position.ContainsNaN())
	{
		return;
	}
	const FBodyAccess Body(Component, BoneName);
	if (auto* Handle = Body.Internal)
	{
		const FVector Offset = Position - Chaos::FParticleUtilitiesXR::GetCoMWorldPosition(Handle);
		Handle->AddForce(Force, AsyncTickPhysics::NeedsWake(*Handle));
		Handle->AddTorque(FVector::CrossProduct(Offset, Force), /*bInvalidate=*/false);
	}
	else if (Body.External)
	{
		Body.External->AddForceAtPosition(Force, Position);
	}
}

void UAsyncTickFunctions::ATP_AddTorque(UPrimitiveComponent* Component, FVector Torque, bool bAccelChange, FName BoneName)
{
	if (Torque.IsZero() || Torque.ContainsNaN())
	{
		return;
	}
	const FBodyAccess Body(Component, BoneName);
	if (auto* Handle = Body.Internal)
	{
		const FVector Moment = bAccelChange ? Chaos::FParticleUtilitiesXR::GetWorldInertia(Handle) * Torque : Torque;
		Handle->AddTorque(Moment, AsyncTickPhysics::NeedsWake(*Handle));
	}
	else if (Body.External)
	{
		Body.External->AddTorqueInRadians(Torque, /*bAllowSubstepping=*/true, bAccelChange);
	}
}

void UAsyncTickFunctions::ATP_AddImpulse(UPrimitiveComponent* Component, FVector Impulse, bool bVelChange, FName BoneName)
{
	if (Impulse.IsZero() || Impulse.ContainsNaN())
	{
		return;
	}
	const FBodyAccess Body(Component, BoneName);
	if (auto* Handle = Body.Internal)
	{
		AsyncTickPhysics::AccumulateLinearImpulse(*Handle, Impulse, bVelChange);
	}
	else if (Body.External)
	{
		Body.External->AddImpulse(Impulse, bVelChange);
	}
}

void UAsyncTickFunctions::ATP_AddImpulseAtPosition(UPrimitiveComponent* Component, FVector Position, FVector Impulse, FName BoneName)
{
	if (Impulse.IsZero() || Impulse.ContainsNaN() || Position.ContainsNaN())
	{
		return;
	}
	const FBodyAccess Body(Component, BoneName);
	if (auto* Handle = Body.Internal)
	{
		const FVector Offset = Position - Chaos::FParticleUtilitiesXR::GetCoMWorldPosition(Handle);
		AsyncTickPhysics::AccumulateLinearImpulse(*Handle, Impulse, false);
		AsyncTickPhysics::AccumulateAngularImpulse(*Handle, FVector::CrossProduct(Offset, Impulse), false);
	}
	else if (Body.External)
	{
		Body.External->AddImpulseAtPosition(Impulse, Position);
	}
}

void UAsyncTickFunctions::ATP_AddAngularImpulseInRadians(UPrimitiveComponent* Component, FVector Torque, bool bVelChange, FName BoneName)
{
	if (Torque.IsZero() || Torque.ContainsNaN())
	{
		return;
	}
	const FBodyAccess Body(Component, BoneName);
	if (auto* Handle = Body.Internal)
	{
		AsyncTickPhysics::AccumulateAngularImpulse(*Handle, Torque, bVelChange);
	}
	else if (Body.External)
	{
		Body.External->AddAngularImpulseInRadians(Torque, bVelChange);
	}
}

void UAsyncTickFunctions::ATP_AddAngularImpulseInDegrees(UPrimitiveComponent* Component, FVector Torque, bool bVelChange, FName BoneName)
{
	ATP_AddAngularImpulseInRadians(Component, FMath::DegreesToRadians(Torque), bVelChange, BoneName);
}

FTransform UAsyncTickFunctions::ATP_GetTransform(UPrimitiveComponent* Component)
{
	const FBodyAccess Body(Component);
	if (auto* Handle = Body.Internal)
	{
		return FTransform(Handle->R(), Handle->X());
	}
	if (Body.External)
	{
		return Body.External->GetUnrealWorldTransform();
	}
	return IsInGameThread() && IsValid(Component) ? Component->GetComponentTransform() : FTransform::Identity;
}

FVector UAsyncTickFunctions::ATP_GetLinearVelocity(UPrimitiveComponent* Component, FName BoneName)
{
	const FBodyAccess Body(Component, BoneName);
	if (Body.Internal)
	{
		return Body.Internal->V();
	}
	return Body.External ? Body.External->GetUnrealWorldVelocity() : FVector::ZeroVector;
}

FVector UAsyncTickFunctions::ATP_GetCoMPosition(UPrimitiveComponent* Component)
{
	const FBodyAccess Body(Component);
	if (Body.Internal)
	{
		return Chaos::FParticleUtilitiesXR::GetCoMWorldPosition(Body.Internal);
	}
	return Body.External ? Body.External->GetCOMPosition() : FVector::ZeroVector;
}

FVector UAsyncTickFunctions::ATP_GetAngularVelocity(UPrimitiveComponent* Component, FName BoneName)
{
	const FBodyAccess Body(Component, BoneName);
	if (Body.Internal)
	{
		return Body.Internal->W();
	}
	return Body.External ? Body.External->GetUnrealWorldAngularVelocityInRadians() : FVector::ZeroVector;
}

void UAsyncTickFunctions::ATP_SetLinearVelocity(UPrimitiveComponent* Component, FVector Velocity, bool bAddToCurrent, FName BoneName)
{
	if (Velocity.ContainsNaN())
	{
		return;
	}
	const FBodyAccess Body(Component, BoneName);
	if (auto* Handle = Body.Internal)
	{
		Handle->SetV(bAddToCurrent ? Handle->V() + Velocity : Velocity);
	}
	else if (Body.External)
	{
		Body.External->SetLinearVelocity(Velocity, bAddToCurrent);
	}
}

void UAsyncTickFunctions::ATP_SetAngularVelocityInRadians(UPrimitiveComponent* Component, FVector AngVelocity, bool bAddToCurrent, FName BoneName)
{
	if (AngVelocity.ContainsNaN())
	{
		return;
	}
	const FBodyAccess Body(Component, BoneName);
	if (auto* Handle = Body.Internal)
	{
		Handle->SetW(bAddToCurrent ? Handle->W() + AngVelocity : AngVelocity);
	}
	else if (Body.External)
	{
		Body.External->SetAngularVelocityInRadians(AngVelocity, bAddToCurrent);
	}
}

void UAsyncTickFunctions::ATP_SetAngularVelocityInDegrees(UPrimitiveComponent* Component, FVector AngVelocity, bool bAddToCurrent, FName BoneName)
{
	ATP_SetAngularVelocityInRadians(Component, FMath::DegreesToRadians(AngVelocity), bAddToCurrent, BoneName);
}

void UAsyncTickFunctions::ATP_SetWorldLocation(USceneComponent* Component, FVector Location)
{
	if (!IsInGameThread() || !IsValid(Component) || Location.ContainsNaN())
	{
		return;
	}
	if (auto* Primitive = Cast<UPrimitiveComponent>(Component); AsyncTickPhysics::ActiveSolver && Primitive)
	{
		if (auto* Handle = FBodyAccess(Primitive).Internal; Handle && Handle->CanTreatAsKinematic())
		{
			// X/R are in actor space. The center-of-mass offset only affects velocity and torque.
			Handle->SetX(Location);
		}
	}
	else
	{
		Component->SetWorldLocation(Location, false, nullptr, ETeleportType::TeleportPhysics);
	}
}

void UAsyncTickFunctions::ATP_SetWorldRotation(UPrimitiveComponent* Component, FRotator Rotation)
{
	if (!IsInGameThread() || !IsValid(Component) || Rotation.ContainsNaN())
	{
		return;
	}
	if (!AsyncTickPhysics::ActiveSolver)
	{
		Component->SetWorldRotation(Rotation, false, nullptr, ETeleportType::TeleportPhysics);
	}
	else if (auto* Handle = FBodyAccess(Component).Internal; Handle && Handle->CanTreatAsKinematic())
	{
		Handle->SetR(Rotation.Quaternion());
	}
}

void UAsyncTickFunctions::ATP_SetWorldLocationAndRotation(UPrimitiveComponent* Component, FVector Location, FRotator Rotation)
{
	if (!IsInGameThread() || !IsValid(Component) || Location.ContainsNaN() || Rotation.ContainsNaN())
	{
		return;
	}
	if (!AsyncTickPhysics::ActiveSolver)
	{
		Component->SetWorldLocationAndRotation(Location, Rotation, false, nullptr, ETeleportType::TeleportPhysics);
	}
	else if (auto* Handle = FBodyAccess(Component).Internal; Handle && Handle->CanTreatAsKinematic())
	{
		Handle->SetR(Rotation.Quaternion());
		Handle->SetX(Location);
	}
}

FVector UAsyncTickFunctions::ATP_GetLinearVelocityAtPoint(UPrimitiveComponent* Component, FVector Point, FName BoneName)
{
	if (Point.ContainsNaN())
	{
		return FVector::ZeroVector;
	}
	const FBodyAccess Body(Component, BoneName);
	if (auto* Handle = Body.Internal)
	{
		const FVector Offset = Point - Chaos::FParticleUtilitiesXR::GetCoMWorldPosition(Handle);
		return Handle->V() + FVector::CrossProduct(Handle->W(), Offset);
	}
	return Body.External ? Body.External->GetUnrealWorldVelocityAtPoint(Point) : FVector::ZeroVector;
}

