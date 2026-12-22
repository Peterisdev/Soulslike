#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FistBarrageActor.generated.h"

class UStaticMesh;
class UStaticMeshComponent;
class USceneComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UAnimSequence;
class UAnimMontage;

/**
 * The Fist Barrage skill.
 *
 *   0.0 s   The caster crouches and backflips 3 m straight away from the enemy (animation
 *           A_FistBarrage_BackflipHikite_InPlace, the capsule is moved along the same curve in code),
 *           invulnerable and without control.
 *   2.3 s   Landed in the hikite stance (both fists at the waist). The body and arms stay still while
 *           black and red spirit fists (the Black Flash palette), 3-5x the size of a real fist, fly out
 *           from both sides of the caster in one direction and spread over the area in front of the caster.
 *   ~4.2 s  One giant spirit fist slams into the target for the heavy final hit.
 *
 * Fully procedural effects (engine primitives only). Spawned and driven by UFistBarrageSubsystem.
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
		bool bRightHand = true;
		bool bGoldBody = false; // alternate body shade: dark crimson instead of black
		FVector Start = FVector::ZeroVector;
		FVector End = FVector::ZeroVector;
		float Speed = 4000.f;
		float Scale = 1.f;
		float Roll = 0.f;
	};

	/** One spirit fist: a clenched fist built from engine spheres, flying from a hand to its impact point. */
	struct FFist
	{
		USceneComponent* Root = nullptr;
		UStaticMeshComponent* Aura = nullptr;
		UStaticMeshComponent* Ring = nullptr; // final fist only
		UMaterialInstanceDynamic* MainMat = nullptr;
		UMaterialInstanceDynamic* AccentMat = nullptr;
		UMaterialInstanceDynamic* AuraMat = nullptr;
		UMaterialInstanceDynamic* TrailMat = nullptr;
		UMaterialInstanceDynamic* RingMat = nullptr;
		FLinearColor MainColor = FLinearColor::White;
		FLinearColor AccentColor = FLinearColor::White;
		FVector Start = FVector::ZeroVector;
		FVector End = FVector::ZeroVector;
		float Birth = 0.f;
		float Travel = 0.2f;
		float ScaleStart = 0.4f;
		float ScaleEnd = 1.f;
		float Roll = 0.f;
		bool bFinal = false;
		bool bImpacted = false;
		bool bHidden = false;
	};

	void FreezeCaster();
	void ThawCaster();
	void SetInputLocked(bool bLocked);
	void DriveCaster();
	void StartBarrage();
	void FireFinal();
	FFist& SpawnFist(const FVector& Start, const FVector& End, float Birth, float Travel, float ScaleStart, float ScaleEnd, float Roll, bool bGoldBody, bool bFinal);
	void UpdateFist(FFist& F);
	void Impact(FFist& F);
	void ApplyHit(const FVector& Point, float Radius, float Damage, bool bHeavy);
	void UpdateHandGlow();
	void Finish();

	AActor* PickTarget() const;
	void GatherTargets(const FVector& Point, float Radius, TArray<AActor*>& Out) const;
	FVector HandLocation(bool bRight) const;

	UPROPERTY() TObjectPtr<UStaticMesh> CubeMesh;
	UPROPERTY() TObjectPtr<UStaticMesh> ConeMesh;
	UPROPERTY() TObjectPtr<UStaticMesh> SphereMesh;
	UPROPERTY() TObjectPtr<UStaticMesh> CylinderMesh;
	UPROPERTY() TObjectPtr<UMaterialInterface> FxMaterial;
	UPROPERTY() TObjectPtr<APawn> Caster;
	UPROPERTY() TObjectPtr<UAnimMontage> Montage;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> HandGlow;
	UPROPERTY() TArray<TObjectPtr<UMaterialInstanceDynamic>> HandGlowMat;
	UPROPERTY() TWeakObjectPtr<AActor> AimTarget;
	UPROPERTY() TWeakObjectPtr<APlayerController> CasterPC;

	TArray<FFist> Fists;
	TArray<FPlan> Plan;
	int32 NextPlan = 0;

	EPhase Phase = EPhase::Idle;
	float Time = 0.f;
	bool bBarrageStarted = false;
	bool bFinalFired = false;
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
	static constexpr float DriveDuration = 3.0f;      // capsule travel (flip + landing settle)
	static constexpr float BarrageStart = 2.3f;       // hikite stance reached
	static constexpr float BarrageDuration = 1.8f;
	static constexpr float FinalTime = BarrageStart + BarrageDuration + 0.1f;
	static constexpr float FinalTravel = 0.32f;
	static constexpr float FinishTime = 4.85f;
	static constexpr int32 NumFists = 38;
};
