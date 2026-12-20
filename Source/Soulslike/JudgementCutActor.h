#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JudgementCutActor.generated.h"

class UStaticMesh;
class UStaticMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UPostProcessComponent;
class UPoseableMeshComponent;
class USkeletalMeshComponent;

/**
 * Vergil-style "Judgement Cut" (Devil May Cry).
 * Time freezes, a ring of spectral swords closes in, dimensional slashes
 * cut a cage around the targets, then the cage shatters and damages everything inside.
 * Fully procedural: only engine primitives are used, no project assets.
 * Spawned and driven by UJudgementCutSubsystem.
 */
UCLASS(NotBlueprintable, NotPlaceable)
class AJudgementCutActor : public AActor
{
	GENERATED_BODY()

public:
	AJudgementCutActor();

	/** Starts the sequence. The actor destroys itself (and restores the world) when done. */
	void Begin(APawn* InCaster);

	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	enum class EKind : uint8 { Slash, Edge, Sword, Disc, Shard, Shock };

	struct FPiece
	{
		EKind Kind = EKind::Slash;
		UStaticMeshComponent* Comp = nullptr;
		UMaterialInstanceDynamic* MID = nullptr;
		float Birth = 0.f;      // sequence time at which it appears
		FVector A = FVector::ZeroVector;   // beam start / generic origin
		FVector B = FVector::ZeroVector;   // beam end / generic direction
		FVector Vel = FVector::ZeroVector;
		FVector AngVel = FVector::ZeroVector;
		FVector Size = FVector::OneVector;
		float Thickness = 2.f;
		float Param = 0.f;
		FLinearColor Color = FLinearColor::White;
		bool bActive = false;
	};

	enum class EPhase : uint8 { Idle, Raise, Draw, Slash, Hold, Shatter, Done };

	FPiece& AddPiece(EKind Kind, UStaticMesh* Mesh, float Birth, const FLinearColor& Color);
	void AddBeam(EKind Kind, const FVector& Start, const FVector& End, float Thickness, float Birth, const FLinearColor& Color);
	void SetColor(FPiece& P, float Intensity, float Alpha) const;

	void GatherTargets(const FVector& Origin, float InRadius, TArray<APawn*>& OutTargets) const;
	void SetInputLocked(bool bLocked);
	void RestoreWorld();
	void BuildScene();
	void StartShatter();
	void ApplyDamagePulse();
	void UpdatePiece(FPiece& P, float Real);
	void UpdatePostProcess(float Real);
	void Finish();

	/** Caster freeze + raised-arm cast pose (before the world freezes). */
	void FreezeCaster();
	void ThawCaster();
	void SetupCastPose();
	void UpdateCastPose(float Alpha);
	void TeardownCastPose();
	void StartCast();

	UPROPERTY() TObjectPtr<UStaticMesh> CubeMesh;
	UPROPERTY() TObjectPtr<UStaticMesh> ConeMesh;
	UPROPERTY() TObjectPtr<UStaticMesh> SphereMesh;
	UPROPERTY() TObjectPtr<UStaticMesh> CylinderMesh;
	UPROPERTY() TObjectPtr<UMaterialInterface> FxMaterial;
	UPROPERTY() TObjectPtr<UPostProcessComponent> PostProcess;
	UPROPERTY() TObjectPtr<APawn> Caster;

	TArray<FPiece> Pieces;

	EPhase Phase = EPhase::Idle;
	float Time = 0.f;          // real (undilated) seconds since Begin
	float ShatterTime = -1.f;  // Time at which the cage shattered
	FVector Center = FVector::ZeroVector;
	float Radius = 400.f;
	float CageHalf = 300.f;
	float GroundZ = 0.f;
	int32 PulsesDone = 0;
	float NextPulseTime = 0.f;
	float SavedGlobalDilation = 1.f;
	float SavedCasterDilation = 1.f;
	bool bDilationApplied = false;
	bool bCasterFrozen = false;
	TEnumAsByte<EMovementMode> SavedMoveMode = MOVE_Walking;
	uint8 SavedCustomMode = 0;
	UPROPERTY() TObjectPtr<UPoseableMeshComponent> CastPose;
	UPROPERTY() TObjectPtr<USkeletalMeshComponent> CasterMesh;
	bool bInputDisabled = false;
	TWeakObjectPtr<APlayerController> CasterPC;

	// Tunables (real seconds)
	/** Delay between pressing the button and the cast: arm raise. Keep within 0.5 - 1.0 s. */
	static constexpr float RaiseDuration = 0.8f;
	static constexpr float DrawDuration = 0.50f;
	static constexpr float SlashDuration = 0.95f;
	static constexpr float HoldDuration = 0.65f;
	static constexpr float FadeDuration = 1.60f;
	static constexpr float SlowDilation = 0.03f;
};
