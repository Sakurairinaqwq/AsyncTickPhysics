#pragma once

#include "CoreMinimal.h"

namespace Chaos { class FPhysicsSolverBase; }

namespace AsyncTickPhysics
{
	// Only the engine's synchronized physics tick may use internal Chaos handles. The
	// debug-only IsInPhysicsThreadContext() cannot make this decision in Shipping.
	inline thread_local Chaos::FPhysicsSolverBase* ActiveSolver = nullptr;

	// Native subtypes may implement NativeAsyncTick without exposing it to reflection.
	// Avoid registering the base class and Blueprint-only children with no events.
	inline bool HasNativeSubclass(const UClass* Class, const UClass* Base)
	{
		while (Class && !Class->HasAnyClassFlags(CLASS_Native))
		{
			Class = Class->GetSuperClass();
		}
		return Class && Class != Base;
	}
}

