#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BlackFlashActor.generated.h"

class UStaticMesh;
class UStaticMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UPostProcessComponent;
class UMaterialInstanceDynamic;

/** How big and how much of the Black Flash to play. The defaults are the full punch effect. */
struct FBlackFlashStyle
{
	float Scale = 1.f;          // sizes of the lightning, core and ring
	float HitStop = 0.18f;       // seconds of near-freeze at the start (0 = none)
	bool bImpactFrames = true;   // the inverted / positive / red stills
	bool bGrade = true;          // the dark-red screen drop afterwards
	bool bBurst = true;          // core, shell, shockwave ring and sparks
	bool bRingOnly = false;      // with bBurst: only the shockwave ring (a sonic boom), no core, shell or sparks
	float FrameScale = 1.f;      // < 1 plays the impact-frame stills faster
	float RingLife = 0.30f;     // seconds the shockwave ring takes to expand and fade
	float BoltScale = 1.f;      // multiplies the number of lightning bolts
	float Duration = 1.0f;      // seconds the actor lives
};

/**
 * Yuji Itadori's Black Flash (Jujutsu Kaisen), modelled on how the anime stages it:
 *  - a one-frame white impact flash, then the screen drops into dark red
 *  - a small black core that collapses, with a red shell and a flat shockwave ring facing the camera
 *  - crackling black lightning with a red edge: forked, tapered, re-rolled in several quick waves so it flickers
 *  - thin red / black slivers streaking away from the point of impact
 *  - a short hit-stop
 * Purely procedural, no project assets. Spawned by UBlackFlashSubsystem when a punch procs.
 */
UCLASS(NotBlueprintable, NotPlaceable)
class ABlackFlashActor : public AActor
{
	GENERATED_BODY()

public:
	ABlackFlashActor();

	/** Plays the effect at Location. Direction points from the puncher towards the target. */
	void Begin(const FVector& Location, const FVector& Direction, const FBlackFlashStyle& InStyle = FBlackFlashStyle());

	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	enum class EKind : uint8 { Core, Shell, Beam, Spark, Ring };

	struct FPiece
	{
		EKind Kind = EKind::Beam;
		UStaticMeshComponent* Comp = nullptr;
		UMaterialInstanceDynamic* MID = nullptr;
		float Birth = 0.f;
		float Life = 0.4f;
		FVector A = FVector::ZeroVector;
		FVector B = FVector::ZeroVector;
		FVector Vel = FVector::ZeroVector;
		FVector Spin = FVector::ZeroVector;
		float Width = 3.f;
		float Intensity = 1.f;
		float Alpha = 1.f;
		float Seed = 0.f;
		FLinearColor Color = FLinearColor::Black;
		bool bShown = false;
	};

	FPiece& AddPiece(EKind Kind, UStaticMesh* Mesh, float Birth, float Life, const FLinearColor& Color, float Intensity, float Alpha);
	/** One run of a bolt, drawn as a black outline plus a red core, tapering from RootWidth to the tip. */
	void AddPolyline(const TArray<FVector>& Points, float RootWidth, float Birth, float Life, bool bHotCore);
	/** Midpoint-displaced jagged line, like real lightning. */
	static void MakeJaggedLine(const FVector& Start, const FVector& End, int32 Levels, float Roughness, TArray<FVector>& Out);
	void AddBolt(const FVector& Dir, float Length, float Birth, float Life, float Width);
	void SpawnWave(int32 WaveIndex);
	void PlaceBeam(FPiece& P, const FVector& From, const FVector& To, float Width, float Grow) const;
	void UpdatePiece(FPiece& P, float Real);
	void RestoreTime();

	UPROPERTY() TObjectPtr<UStaticMesh> CubeMesh;
	UPROPERTY() TObjectPtr<UStaticMesh> SphereMesh;
	UPROPERTY() TObjectPtr<UMaterialInterface> FxMaterial;
	UPROPERTY() TObjectPtr<UPostProcessComponent> PostProcess;
	UPROPERTY() TObjectPtr<UMaterialInterface> ImpactMaterial;            // M_ImpactFrame (post process)
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> ImpactMID;
	void UpdateImpactFrames();

	TArray<FPiece> Pieces;
	FVector Origin = FVector::ZeroVector;
	FVector Forward = FVector::ForwardVector;
	int32 NextWave = 0;
	float Time = 0.f;
	FBlackFlashStyle Style;
	bool bHitStopActive = false;
	float SavedDilation = 1.f;

	static constexpr float HitStopDilation = 0.04f;
};
