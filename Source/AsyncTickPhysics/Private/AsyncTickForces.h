#pragma once

#include "Chaos/SimCallbackObject.h"
#include "Chaos/Framework/PhysicsProxyBase.h"

struct FAsyncTickForce
{
	FVector Vector;
	bool bAccelChange;
	// The same particle index can later be reused by an unrelated body. Only
	// compare identity, never read the timestamp's game-thread fields here.
	TSharedPtr<FProxyTimestampBase, ESPMode::ThreadSafe> Identity;
};

struct FAsyncTickForceInput : public Chaos::FSimCallbackInput
{
	TMap<Chaos::FUniqueIdx, FAsyncTickForce> Changes;
	uint64 Revision = 0;
	void Reset() { Changes.Reset(); }
};

// This callback is independent from the synchronized Blueprint callback. It can
// run entirely on the physics thread and never accesses a UObject.
class FAsyncTickForces final : public Chaos::TSimCallbackObject<FAsyncTickForceInput, Chaos::FSimCallbackNoOutput,
	Chaos::ESimCallbackOptions::Presimulate | Chaos::ESimCallbackOptions::ParticleUnregister>
{
public:
	bool SetForce_External(Chaos::FSingleParticlePhysicsProxy* Proxy, const FVector& Force, bool bAccelChange);
	bool HasActiveForces_External() const { return !ActiveForceIds_External.IsEmpty(); }
	virtual FName GetFNameForStatId() const override;

private:
	virtual void OnPreSimulate_Internal() override;
	virtual void OnParticleUnregistered_Internal(TArray<TTuple<Chaos::FUniqueIdx, Chaos::FSingleParticlePhysicsProxy*>>& Proxies) override;

	uint64 NextRevision_External = 0;
	TSet<Chaos::FUniqueIdx> ActiveForceIds_External;
	uint64 LastRevision_Internal = 0;
	TMap<Chaos::FUniqueIdx, FAsyncTickForce> ActiveForces_Internal;
};

