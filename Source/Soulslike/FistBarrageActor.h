#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BlackFlashActor.h"
#include "FistBarrageActor.generated.h"

class UStaticMesh;
class UStaticMeshComponent;
class USceneComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UAnimSequence;
class UAnimMontage;
class UPostProcessComponent;

/**
 * The Fist Barrage skill.
 *
 *   0.0 s   The caster crouches and backflips 3 m straight away from the enemy (animation
 *           A_FistBarrage_BackflipHikite_InPlace, the capsule is moved along the same curve in code),
 *           invulnerable and without control.
 *   2.3 s   Landed in the hikite stance. The body and arms stay still while ranks of armoured black and
 *           red spirit fists materialise in the air beside and behind the caster ("Gate of Babylon"
 *           style), hover for a moment, then each one shoots dead straight at a point in a 3-5 m wide
 *           strip around the target, so a whole row of enemies standing side by side is covered.
 *
 * Fully procedural effects (engine primitives plus the M_SpiritFist material). Spawned and driven by
 * UFistBarrageSubsystem.
 */
UCLASS(NotBlueprintable, NotPlaceable)
class AFistBarrageActor : public AActor
{
	GENERATED_BODY()

public:
	AFistBarrageActor();

	/** Starts the sequence. The actor destroys itself (and gives control back) when done. */
	void Begin(APawn* InCaster);

	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	enum class EPhase : uint8 { Idle, Running, Done };

	/** A planned spirit fist (decided when the barrage starts, spawned when its time comes). */
	struct FPlan
	{
		float Birth = 0.f;
		bool bAlt = false; // dark crimson body instead of black
		FVector Start = FVector::ZeroVector;
		FVector End = FVector::ZeroVector;
		float Scale = 1.f;
		float Speed = 1.f;     // flight speed multiplier
		float Hover = 0.4f;    // seconds hanging in the air before it fires
		float GroundZ = 0.f;   // ground height under the landing point
		bool bHeavy = false;   // big, slow fist
		bool bFinisher = false; // one of the two huge fists that end the skill
		float Side = 0.f;       // finishers: -1 left, +1 right (the right one is a mirror image of the left)
	};

	/** One spirit fist (pooled): an armoured fist built from engine primitives that hovers, then flies straight. */
	struct FFist
	{
		USceneComponent* Root = nullptr;           // the fist itself
		UStaticMeshComponent* Aura = nullptr;      // glow that follows the fist, then bursts on impact
		UStaticMeshComponent* Portal = nullptr;    // ripple left behind at the spawn point
		UMaterialInstanceDynamic* MainMat = nullptr;
		UMaterialInstanceDynamic* AccentMat = nullptr;
		UMaterialInstanceDynamic* AuraMat = nullptr;
		UMaterialInstanceDynamic* TrailMat = nullptr;
		UMaterialInstanceDynamic* PortalMat = nullptr;
		UStaticMeshComponent* Portal2 = nullptr;   // finisher only: second, denser crack layer
		UMaterialInstanceDynamic* Portal2Mat = nullptr;
		FVector Start = FVector::ZeroVector;
		FVector End = FVector::ZeroVector;
		float Birth = 0.f;
		float Travel = 0.2f;
		float Scale = 1.f;
		float ImpactTime = 0.f;
		float RiftSeed = 0.f;
		float RiftRoll = 0.f;
		float Side = 0.f;
		float Hover = 0.4f;
		float GroundZ = 0.f;
		float NextCrackle = 0.f;
		bool bHeavy = false;
		bool bFinisher = false;
		bool bLaunched = false;
		bool bActive = false;
		bool bImpacted = false;
	};

	void FreezeCaster();
	void ThawCaster();
	void SetInputLocked(bool bLocked);
	void DriveCaster();
	void StartBarrage();
	FFist* CreateFist();
	FFist* ActivateFist(const FPlan& P);
	void UpdateFist(FFist& F);
	void Impact(FFist& F);
	void ApplyHit(const FVector& Point, float Radius, float Damage);
	void Finish();

	// --- finishing touches
	struct FCrack { UStaticMeshComponent* Comp = nullptr; UMaterialInstanceDynamic* MID = nullptr; float Birth = 0.f; float Scale = 1.f; };
	struct FDebris { UStaticMeshComponent* Comp = nullptr; FVector Vel = FVector::ZeroVector; FVector Spin = FVector::ZeroVector; float Birth = -10.f; float Life = 0.6f; float Size = 10.f; };
	void AddCrack(const FVector& OnGround, float Size);
	void AddDebris(const FVector& At, int32 Count, float Power, float Size);
	void UpdateExtras(float Real);
	void DriveCamera(float Real);
	void RestoreCamera();
	void UpdateCharge();
	void SpawnFlash(const FVector& At, const FVector& Dir, const FBlackFlashStyle& Style);

	AActor* PickTarget() const;
	void CollectTargets(TArray<AActor*>& Out) const;
	void SetFistVisible(FFist& F, bool bVisible);

	UPROPERTY() TObjectPtr<UStaticMesh> CubeMesh;
	UPROPERTY() TObjectPtr<UStaticMesh> SphereMesh;
	UPROPERTY() TObjectPtr<UStaticMesh> CylinderMesh;
	UPROPERTY() TObjectPtr<UStaticMesh> PlaneMesh;
	UPROPERTY() TObjectPtr<UStaticMesh> FistMesh; // scanned closed fist (SM_SpiritFistMesh), 895 triangles
	UPROPERTY() TObjectPtr<UMaterialInterface> FxMaterial;   // translucent glow
	UPROPERTY() TObjectPtr<UMaterialInterface> FistMaterial; // opaque armoured look
	UPROPERTY() TObjectPtr<UMaterialInterface> RiftMaterial; // cracked-space portal (M_SpaceCrack)
	UPROPERTY() TObjectPtr<UMaterialInterface> TrailMaterial; // soft tapered streak behind a fist (M_SpiritTrail)
	UPROPERTY() TObjectPtr<UMaterialInterface> GlowMaterial;  // soft view-facing glow (M_SpiritGlow)
	UPROPERTY() TObjectPtr<APawn> Caster;
	UPROPERTY() TObjectPtr<UAnimMontage> Montage;
	UPROPERTY() TWeakObjectPtr<AActor> AimTarget;
	UPROPERTY() TWeakObjectPtr<APlayerController> CasterPC;
	UPROPERTY() TArray<TWeakObjectPtr<AActor>> TargetCache;

	TArray<TUniquePtr<FFist>> Pool;
	TArray<TUniquePtr<FCrack>> Cracks;
	TArray<FDebris> DebrisPool;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> DebrisMat;
	int32 NextDebris = 0;
	UPROPERTY() TObjectPtr<UPostProcessComponent> Grade;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> ChargeOrb[2];
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> ChargeMat[2];
	FRotator AppliedShake = FRotator::ZeroRotator;
	float ShakeEnergy = 0.f;
	float FinisherShake = 0.f;
	float NextChargeBolt = 0.f;
	int32 WhooshCounter = 0;
	bool bSnapDone = false;
	int32 ChargeSide = 0;
	bool bFinisherLanded = false;
	bool bLaunchFrames = false;
	float FinisherLandTime = 0.f;
	FVector FinisherPoint = FVector::ZeroVector;

	TArray<FPlan> Plan;
	int32 NextPlan = 0;
	float CacheTime = -10.f;

	EPhase Phase = EPhase::Idle;
	float Time = 0.f;
	bool bBarrageStarted = false;
	TArray<int32> SlotOrder;
	bool bCasterFrozen = false;
	bool bInputDisabled = false;
	bool bSavedCanBeDamaged = true;
	TEnumAsByte<EMovementMode> SavedMoveMode = MOVE_Walking;
	uint8 SavedCustomMode = 0;

	FVector StartLocation = FVector::ZeroVector;
	FVector Facing = FVector::ForwardVector; // horizontal; the flip travels opposite to it
	FVector Aim = FVector::ForwardVector;    // horizontal direction of the barrage
	FVector TargetPoint = FVector::ZeroVector;
	float MeleeDamage = 1.f;

	// Tunables (seconds)
	static constexpr float FlipRate = 1.7f;           // animation / flip speed multiplier
	static constexpr float DriveDuration = 3.0f;      // capsule travel in animation seconds (flip + landing settle)
	static constexpr float BarrageStart = 1.4f;       // hikite stance reached (real seconds)
	static constexpr float BarrageDuration = 2.2f;    // spread of the spawn times
	static constexpr float HoverTime = 0.4f;          // fists hang in the air before they fire
	static constexpr float FistSpeed = 5500.f;
	static constexpr float FinishTime = 5.6f;
	static constexpr int32 NumWaves = 3;              // rolling waves of fists, each rippling from the middle outwards
	static constexpr float WaveGap = 0.62f;           // seconds between the start of two waves
	static constexpr float RollSpan = 0.50f;          // seconds a wave takes to ripple from the centre to the edge
	static constexpr float FinisherBirth = 3.45f;     // the huge closing fist appears
	static constexpr float FinisherHover = 0.75f;
	static constexpr int32 PoolSize = 80;
};
