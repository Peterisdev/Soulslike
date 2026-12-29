#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Camera/CameraModifier.h"
#include "ComboSubsystem.generated.h"

class UAnimMontage;
class UAnimSequence;
class UAnimInstance;
class UInputComponent;
class ACharacter;
class APlayerController;

/** A short, decaying camera jolt used for the weight of a landed hit (adds to the final view only). */
UCLASS()
class UComboShakeModifier : public UCameraModifier
{
	GENERATED_BODY()
public:
	void Kick(float Strength) { Amp = FMath::Max(Amp, Strength); }
	virtual bool ModifyCamera(float DeltaTime, FMinimalViewInfo& InOutPOV) override;
private:
	float Amp = 0.f;
	float Phase = 0.f;
};

/**
 * Stellar Blade style combo attacks for the player, without touching any Blueprint.
 *
 *   X (gamepad) / J : light attack   - chains  Jab+Cross > Cross > Hook > Quad Punch
 *   Y (gamepad) / K : heavy attack   - kicks and the uppercut, branching off every light attack
 *   (LB + X is the Fist Barrage, so a plain X / Y press is only used when LB is not held)
 *
 * The first attack from idle also raises the fighting stance. The stance idles while standing still and
 * relaxes back to idle after a few seconds without a follow-up attack. Presses are buffered, so a press made
 * early in an attack starts the next one the moment the current one allows it; moving the stick once an attack
 * has landed cancels its recovery into movement.
 *
 * The animations are the retargeted Mixamo clips in /Game/Mixamo/MC_S, played in the "DefaultSlot" of the
 * character's animation Blueprint as runtime montages. If those assets are missing the system stays inactive.
 * Hits go through the Black Flash subsystem, so the flash chance, damage and skill-energy gain behave as for punches.
 *
 * Console variables:  combo.Enabled (0 = off),  combo.StanceTime (seconds in stance without attacking),  combo.Debug (1 = log)
 * Console commands:   ComboLight,  ComboHeavy  (same as X / Y)
 */
UCLASS()
class UComboSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	void PressLight() { Press(0); }
	void PressHeavy() { Press(1); }

	/** True from the first attack until the stance has relaxed again. */
	bool InStance() const { return Phase != EPhase::Idle; }
	bool IsAttacking() const { return Phase == EPhase::Attack; }

private:
	enum class EPhase : uint8 { Idle, Attack, Stance, Relax };

	struct FStrike
	{
		float Time;      // seconds into the clip when the limb reaches the target
		FName Bone;      // the limb that strikes
		float Weight;    // share of the move's damage
		float Radius;
	};

	struct FMove
	{
		const TCHAR* Name;
		const TCHAR* Asset;
		float Start;     // clip time the attack begins at (skips the slow part of the wind-up)
		float Link;      // from here the next attack may start / movement may cancel
		float End;       // back on guard: the stance idle takes over
		float Damage;    // multiple of the player's Melee Damage for the whole attack
		float Knock;     // push speed of the last strike
		float MaxLunge;  // how far the player steps towards the target
		TArray<FStrike> Strikes;
		int32 Next[2];   // move that follows on a light (0) / heavy (1) press, -1 = none
	};

	// A struck character's body flinches: its mesh is pushed back and tilted away from the hit, then settles.
	struct FRecoil
	{
		TWeakObjectPtr<ACharacter> Target;
		FVector BaseLoc = FVector::ZeroVector;
		FQuat BaseRot = FQuat::Identity;
		FVector Dir = FVector::ForwardVector;
		float Age = 0.f;
		float Strength = 1.f;
	};

	struct FStrikeState
	{
		bool bHavePrev = false;
		bool bDone = false;
		FVector Prev = FVector::ZeroVector;
		TSet<TWeakObjectPtr<AActor>> Hit;
	};

	void BuildMoves();
	void BindInput(APlayerController* PC);
	void PollPad(APlayerController* PC);
	void Press(int32 Key);
	bool StartMove(int32 MoveIndex);
	void TickAttack(float DeltaTime, ACharacter* Ch, UAnimInstance* Anim, float MoveMag);
	void TickStance(float DeltaTime, ACharacter* Ch, UAnimInstance* Anim, float MoveMag);
	void FinishAttack(ACharacter* Ch, UAnimInstance* Anim, bool bPlayStance);
	void PlayStance(UAnimInstance* Anim);
	void StartRelax(UAnimInstance* Anim);
	void ResetAll(UAnimInstance* Anim);
	void SetMoveLock(bool bLock);
	void ProcessStrikes(float Pos, ACharacter* Ch, UAnimInstance* Anim);
	void AddRecoil(AActor* Target, const FVector& Dir, float Strength);
	void TickRecoils(float DeltaTime);
	UAnimSequence* GetClip(const TCHAR* Path);
	AActor* PickTarget(ACharacter* Ch, const FVector& DesiredDir) const;
	FVector GetMoveInputWorld(float& OutMagnitude) const;

	UPROPERTY() TObjectPtr<UInputComponent> BoundInput;
	UPROPERTY() TWeakObjectPtr<APlayerController> BoundController;
	UPROPERTY() TObjectPtr<UComboShakeModifier> Shake;
	bool bPadXDown = false;
	bool bPadYDown = false;
	UPROPERTY() TMap<FString, TObjectPtr<UAnimSequence>> Clips;
	UPROPERTY() TObjectPtr<UAnimMontage> CurrentMontage;
	UPROPERTY() TObjectPtr<UAnimMontage> StanceMontage;
	UPROPERTY() TObjectPtr<UAnimMontage> RelaxMontage;

	TArray<FMove> Moves;
	TArray<FStrikeState> StrikeStates;
	int32 Roots[2] = { 0, 4 };

	EPhase Phase = EPhase::Idle;
	int32 CurrentMove = -1;
	int32 Buffered = -1;          // 0 = light, 1 = heavy, -1 = none
	int32 ChainMove = -1;         // the last finished attack, so a press shortly after continues its combo
	double ChainExpire = 0.0;
	float StanceTimer = 0.f;
	float HitStopLeft = 0.f;
	float CurRate = 1.f;
	TArray<FRecoil> Recoils;
	bool bMoveLocked = false;
	bool bClipsMissing = false;
	bool bWarnedMissing = false;

	// Per-attack movement
	float FacingYaw = 0.f;
	bool bFace = false;
	FVector LungeDir = FVector::ForwardVector;
	float LungeTotal = 0.f;
	float LungeDone = 0.f;
	float LungeStart = 0.f;
	float LungeEnd = 0.f;
	float FaceUntil = 0.f;
	float CurLink = 0.f;   // this attack's link / end times, kept clear of the clip's own blend-out
	float CurEnd = 0.f;
};



