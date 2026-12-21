#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Subsystems/WorldSubsystem.h"
#include "LockOnSubsystem.generated.h"

class UStaticMesh;
class UStaticMeshComponent;
class UMaterialInstanceDynamic;
class UInputComponent;

/** Red diamond that hovers on the locked target and always faces the camera. */
UCLASS(NotBlueprintable, NotPlaceable)
class ALockOnMarker : public AActor
{
	GENERATED_BODY()

public:
	ALockOnMarker();

	/** Places the marker on TargetPoint, facing CameraLocation. */
	void Place(const FVector& TargetPoint, const FVector& CameraLocation, float Time);
	void SetShown(bool bShown);

private:
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> Edges;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> Dot;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> MID;
};

/**
 * Soulslike target lock-on for the player, without touching any Blueprint.
 *
 *   Tab / Middle Mouse / Right Stick click : lock on the best target in view, or release
 *   Mouse wheel (or Q / E)                 : switch to the next target to the right / left
 *
 * While locked the camera keeps the target in frame, and the character turns to face it when
 * standing still or attacking. The lock drops when the target dies, is lost behind cover or is
 * too far away. Judgement Cut aims at the locked target.
 *
 * Also pulls the follow camera back by cam.DistanceScale (default 1.5) so more of the surroundings is visible.
 *
 * Console variables: lock.Enabled (0 = off), cam.DistanceScale (1 = original camera distance)
 */
UCLASS()
class ULockOnSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	AActor* GetTarget() const { return Target.Get(); }

	void Toggle();
	void CycleRight() { Cycle(+1); }
	void CycleLeft() { Cycle(-1); }

private:
	struct FCandidate { AActor* Actor; float Score; float Side; };

	static bool IsLockable(const AActor* Actor);
	FVector GetAimPoint(const AActor* Actor) const;
	bool HasLineOfSight(const FVector& From, const AActor* Actor) const;
	void GatherCandidates(TArray<FCandidate>& Out, float MaxAngleDeg, float MaxDistance) const;
	void Cycle(int32 Direction);
	void SetTarget(AActor* NewTarget);
	void ClearTarget();

	UPROPERTY() TObjectPtr<UInputComponent> BoundInput;
	UPROPERTY() TWeakObjectPtr<APlayerController> BoundController;
	UPROPERTY() TWeakObjectPtr<AActor> Target;
	UPROPERTY() TObjectPtr<ALockOnMarker> Marker;

	TWeakObjectPtr<APawn> CameraPawn;
	float OriginalArmLength = 0.f;
	float LostSightTime = 0.f;
	float Clock = 0.f;
};
