#include "ComboSubsystem.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Components/InputComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "BlackFlashSubsystem.h"
#include "FistBarrageSubsystem.h"
#include "LockOnSubsystem.h"
#include "SoulslikeUtil.h"

static TAutoConsoleVariable<int32> CVarComboEnabled(
	TEXT("combo.Enabled"), 1,
	TEXT("1 = combo attacks on X / Y (gamepad) and J / K (keyboard), 0 = fully disabled."),
	ECVF_Default);

static TAutoConsoleVariable<float> CVarComboStanceTime(
	TEXT("combo.StanceTime"), 3.0f,
	TEXT("Seconds the fighting stance is held without a follow-up attack before the character relaxes to idle."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarComboDebug(
	TEXT("combo.Debug"), 0,
	TEXT("1 = log every combo state change."),
	ECVF_Default);

static FAutoConsoleCommandWithWorld CmdComboLight(
	TEXT("ComboLight"), TEXT("Presses the light attack (X)."),
	FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		if (World) { if (UComboSubsystem* S = World->GetSubsystem<UComboSubsystem>()) { S->PressLight(); } }
	}));

static FAutoConsoleCommandWithWorld CmdComboHeavy(
	TEXT("ComboHeavy"), TEXT("Presses the heavy attack (Y)."),
	FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		if (World) { if (UComboSubsystem* S = World->GetSubsystem<UComboSubsystem>()) { S->PressHeavy(); } }
	}));

namespace
{
	const FName SlotName(TEXT("DefaultSlot"));
	const TCHAR* StanceClip = TEXT("/Game/Mixamo/MC_S/Stance_Idle.Stance_Idle");
	const TCHAR* RelaxClip = TEXT("/Game/Mixamo/MC_S/Fight_Idle_To_Standing_Idle.Fight_Idle_To_Standing_Idle");
	constexpr float ChainGrace = 0.35f;     // a press this soon after an attack ended still continues its combo
	constexpr float StrikeBefore = 0.12f;   // the hit window opens this long before the strike time
	constexpr float StrikeAfter = 0.05f;
	constexpr float AimRange = 600.f;
	constexpr float AimConeDeg = 80.f;
	constexpr float OwnRadius = 34.f;       // the player's capsule radius
	constexpr float AttackRate = 1.15f;     // attacks play a little faster than the clips so they snap
	constexpr float MaxStepBack = 55.f;     // how far the player may back off when too close to the target
	// How far the striking limb reaches in front of the player's origin at the strike (measured from the clips), per move.
	constexpr float MoveReach[7] = { 118.f, 112.f, 84.f, 90.f, 128.f, 74.f, 142.f };

	void DebugLog(const FString& Text)
	{
		if (CVarComboDebug.GetValueOnGameThread() != 0)
		{
			UE_LOG(LogTemp, Log, TEXT("Combo: %s"), *Text);
		}
	}
}

bool UComboSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld();
}

TStatId UComboSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UComboSubsystem, STATGROUP_Tickables);
}

void UComboSubsystem::BuildMoves()
{
	if (!Moves.IsEmpty())
	{
		return;
	}
	// Times are seconds into each clip, measured from the animation itself: when the limb is fully extended,
	// when the body is back on guard, and when the stick may cancel the recovery.
	auto Hand = [](float T, const TCHAR* Bone, float W) { return FStrike{ T, FName(Bone), W, 34.f }; };
	auto Foot = [](float T, const TCHAR* Bone, float W) { return FStrike{ T, FName(Bone), W, 44.f }; };

	// 0  Jab + Cross            X
	Moves.Add({ TEXT("Jab+Cross"), TEXT("/Game/Mixamo/MC_S/Jab_Cross.Jab_Cross"),
		0.10f, 1.05f, 1.50f, 1.0f, 150.f, 95.f,
		{ Hand(0.40f, TEXT("hand_l"), 0.4f), Hand(0.63f, TEXT("hand_r"), 0.6f) }, { 1, 5 } });
	// 1  Cross                  X X
	Moves.Add({ TEXT("Cross"), TEXT("/Game/Mixamo/MC_S/Cross_Punch.Cross_Punch"),
		0.75f, 1.45f, 1.80f, 1.0f, 180.f, 95.f,
		{ Hand(1.13f, TEXT("hand_r"), 1.0f) }, { 2, 6 } });
	// 2  Hook                   X X X
	Moves.Add({ TEXT("Hook"), TEXT("/Game/Mixamo/MC_S/Hook.Hook"),
		0.55f, 1.30f, 1.65f, 1.2f, 220.f, 80.f,
		{ Hand(0.92f, TEXT("hand_l"), 1.0f) }, { 3, 6 } });
	// 3  Quad Punch (finisher)  X X X X
	Moves.Add({ TEXT("Quad Punch"), TEXT("/Game/Mixamo/MC_S/Quad_Punch.Quad_Punch"),
		0.30f, 1.70f, 1.70f, 2.0f, 480.f, 110.f,
		{ Hand(0.50f, TEXT("hand_l"), 0.2f), Hand(0.70f, TEXT("hand_r"), 0.2f), Hand(0.90f, TEXT("hand_l"), 0.2f), Hand(1.17f, TEXT("hand_r"), 0.4f) }, { -1, -1 } });
	// 4  Mma Kick               Y
	Moves.Add({ TEXT("Mma Kick"), TEXT("/Game/Mixamo/MC_S/Mma_Kick.Mma_Kick"),
		0.30f, 1.15f, 1.65f, 1.6f, 320.f, 100.f,
		{ Foot(0.73f, TEXT("foot_r"), 1.0f) }, { 1, 5 } });
	// 5  Uppercut               X Y   /  Y Y
	Moves.Add({ TEXT("Uppercut"), TEXT("/Game/Mixamo/MC_S/Uppercut.Uppercut"),
		0.00f, 0.85f, 1.20f, 1.5f, 360.f, 85.f,
		{ Hand(0.47f, TEXT("hand_l"), 1.0f) }, { -1, -1 } });
	// 6  Roundhouse Kick        X X Y  /  X X X Y
	Moves.Add({ TEXT("Roundhouse"), TEXT("/Game/Mixamo/MC_S/Roundhouse_Kick.Roundhouse_Kick"),
		0.55f, 2.15f, 2.15f, 1.6f, 420.f, 110.f,
		{ Foot(1.10f, TEXT("foot_r"), 1.0f) }, { -1, -1 } });
}

UAnimSequence* UComboSubsystem::GetClip(const TCHAR* Path)
{
	if (TObjectPtr<UAnimSequence>* Found = Clips.Find(Path))
	{
		return Found->Get();
	}
	UAnimSequence* Clip = LoadObject<UAnimSequence>(nullptr, Path);
	Clips.Add(Path, Clip);
	return Clip;
}

void UComboSubsystem::BindInput(APlayerController* PC)
{
	if (BoundInput && BoundController.IsValid())
	{
		BoundController->PopInputComponent(BoundInput);
	}
	BoundInput = NewObject<UInputComponent>(PC, TEXT("ComboInput"));
	BoundInput->Priority = 10;
	BoundInput->bBlockInput = false;
	// Gamepad X / Y only count without LB held (LB + X is the Fist Barrage).
	BoundInput->BindKey(EKeys::J, IE_Pressed, this, &UComboSubsystem::PressLight);
	BoundInput->BindKey(EKeys::K, IE_Pressed, this, &UComboSubsystem::PressHeavy);
	PC->PushInputComponent(BoundInput);
	BoundController = PC;
}

bool UComboShakeModifier::ModifyCamera(float DeltaTime, FMinimalViewInfo& InOutPOV)
{
	Super::ModifyCamera(DeltaTime, InOutPOV);
	if (Amp > 0.05f)
	{
		Phase += DeltaTime * 85.f;
		const float S = FMath::Sin(Phase) * Amp;
		const float C = FMath::Cos(Phase * 1.3f) * Amp;
		InOutPOV.Location += InOutPOV.Rotation.RotateVector(FVector(0.f, S * 0.6f, C * 0.5f));
		InOutPOV.Rotation.Pitch += C * 0.12f;
		InOutPOV.Rotation.Yaw += S * 0.10f;
		Amp = FMath::Max(0.f, Amp - Amp * 11.f * DeltaTime - DeltaTime * 0.5f);
	}
	return false;
}

// X / Y on the pad: edge detection on the key state. LB + X / Y is reserved for the skills, so those are ignored here.
void UComboSubsystem::PollPad(APlayerController* PC)
{
	const bool bX = PC->IsInputKeyDown(EKeys::Gamepad_FaceButton_Left);
	const bool bY = PC->IsInputKeyDown(EKeys::Gamepad_FaceButton_Top);
	const bool bLB = PC->IsInputKeyDown(EKeys::Gamepad_LeftShoulder);
	if (bX && !bPadXDown) { DebugLog(bLB ? TEXT("pad X ignored (LB held)") : TEXT("pad X")); if (!bLB) { PressLight(); } }
	if (bY && !bPadYDown) { DebugLog(bLB ? TEXT("pad Y ignored (LB held)") : TEXT("pad Y")); if (!bLB) { PressHeavy(); } }
	bPadXDown = bX;
	bPadYDown = bY;
}
FVector UComboSubsystem::GetMoveInputWorld(float& OutMagnitude) const
{
	OutMagnitude = 0.f;
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (!PC)
	{
		return FVector::ZeroVector;
	}
	float X = PC->GetInputAnalogKeyState(EKeys::Gamepad_LeftX);
	float Y = PC->GetInputAnalogKeyState(EKeys::Gamepad_LeftY);
	if (PC->IsInputKeyDown(EKeys::D)) { X += 1.f; }
	if (PC->IsInputKeyDown(EKeys::A)) { X -= 1.f; }
	if (PC->IsInputKeyDown(EKeys::W)) { Y += 1.f; }
	if (PC->IsInputKeyDown(EKeys::S)) { Y -= 1.f; }
	FVector2D V(X, Y);
	OutMagnitude = FMath::Min(1.f, V.Size());
	if (OutMagnitude < KINDA_SMALL_NUMBER)
	{
		return FVector::ZeroVector;
	}
	const FRotator Yaw(0.f, PC->GetControlRotation().Yaw, 0.f);
	const FVector Forward = FRotationMatrix(Yaw).GetUnitAxis(EAxis::X);
	const FVector Right = FRotationMatrix(Yaw).GetUnitAxis(EAxis::Y);
	return (Forward * V.Y + Right * V.X).GetSafeNormal();
}

AActor* UComboSubsystem::PickTarget(ACharacter* Ch, const FVector& DesiredDir) const
{
	// The locked-on target always wins.
	if (const ULockOnSubsystem* Lock = GetWorld()->GetSubsystem<ULockOnSubsystem>())
	{
		AActor* Locked = Lock->GetTarget();
		if (Locked && SoulslikeUtil::IsHittable(Locked) && FVector::Dist(Locked->GetActorLocation(), Ch->GetActorLocation()) <= AimRange * 1.5f)
		{
			return Locked;
		}
	}
	AActor* Best = nullptr;
	float BestScore = TNumericLimits<float>::Max();
	const float CosCone = FMath::Cos(FMath::DegreesToRadians(AimConeDeg));
	for (TActorIterator<APawn> It(GetWorld()); It; ++It)
	{
		APawn* P = *It;
		if (P == Ch || !SoulslikeUtil::IsHittable(P))
		{
			continue;
		}
		const FVector To = P->GetActorLocation() - Ch->GetActorLocation();
		const float Dist = To.Size2D();
		if (Dist > AimRange || Dist < KINDA_SMALL_NUMBER)
		{
			continue;
		}
		const float Cos = FVector::DotProduct(To.GetSafeNormal2D(), DesiredDir.GetSafeNormal2D());
		if (Cos < CosCone)
		{
			continue;
		}
		const float Score = Dist + (1.f - Cos) * 400.f;
		if (Score < BestScore) { BestScore = Score; Best = P; }
	}
	return Best;
}

void UComboSubsystem::SetMoveLock(bool bLock)
{
	if (bLock == bMoveLocked)
	{
		return;
	}
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		PC->SetIgnoreMoveInput(bLock);
		bMoveLocked = bLock;
	}
}

void UComboSubsystem::Press(int32 Key)
{
	if (CVarComboEnabled.GetValueOnGameThread() == 0 || bClipsMissing)
	{
		return;
	}
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	ACharacter* Ch = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	UAnimInstance* Anim = (Ch && Ch->GetMesh()) ? Ch->GetMesh()->GetAnimInstance() : nullptr;
	if (!Ch || !Anim || !Ch->GetCharacterMovement() || !Ch->GetCharacterMovement()->IsMovingOnGround())
	{
		return;
	}
	if (const UFistBarrageSubsystem* Fist = GetWorld()->GetSubsystem<UFistBarrageSubsystem>())
	{
		if (Fist->IsCasting()) { return; }
	}

	if (Phase == EPhase::Attack)
	{
		Buffered = Key; // the latest press wins; it fires as soon as the current attack allows
		DebugLog(FString::Printf(TEXT("buffered %s"), Key == 0 ? TEXT("X") : TEXT("Y")));
		return;
	}

	// Another system's montage (a Blueprint attack, a hit reaction...) is playing: leave it alone.
	const bool bOwnMontage = (StanceMontage && Anim->Montage_IsActive(StanceMontage)) || (RelaxMontage && Anim->Montage_IsActive(RelaxMontage));
	if (Anim->IsAnyMontagePlaying() && !bOwnMontage)
	{
		return;
	}

	BuildMoves();
	int32 Index = Roots[Key];
	const double Now = GetWorld()->GetTimeSeconds();
	if (Phase == EPhase::Stance && ChainMove >= 0 && Now < ChainExpire)
	{
		const int32 Next = Moves[ChainMove].Next[Key];
		if (Next >= 0) { Index = Next; }
	}
	StartMove(Index);
}

bool UComboSubsystem::StartMove(int32 MoveIndex)
{
	BuildMoves();
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	ACharacter* Ch = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	UAnimInstance* Anim = (Ch && Ch->GetMesh()) ? Ch->GetMesh()->GetAnimInstance() : nullptr;
	if (!Ch || !Anim || !Moves.IsValidIndex(MoveIndex))
	{
		return false;
	}
	const FMove& M = Moves[MoveIndex];
	UAnimSequence* Clip = GetClip(M.Asset);
	if (!Clip)
	{
		bClipsMissing = true;
		if (!bWarnedMissing)
		{
			bWarnedMissing = true;
			UE_LOG(LogTemp, Warning, TEXT("Combo: clip %s not found (Content/Mixamo/MC_S). Combo attacks are inactive."), M.Asset);
		}
		return false;
	}

	// Face the target (locked-on, else the closest enemy in front of the stick direction) and step in towards it.
	float Mag = 0.f;
	const FVector InDir = GetMoveInputWorld(Mag);
	const FVector Desired = Mag > 0.25f ? InDir : Ch->GetActorForwardVector();
	AActor* Target = PickTarget(Ch, Desired);
	bFace = true;
	if (Target)
	{
		FacingYaw = (Target->GetActorLocation() - Ch->GetActorLocation()).GetSafeNormal2D().Rotation().Yaw;
	}
	else if (Mag > 0.25f)
	{
		FacingYaw = InDir.Rotation().Yaw;
	}
	else
	{
		bFace = false;
		FacingYaw = Ch->GetActorRotation().Yaw;
	}
	LungeDir = FRotator(0.f, FacingYaw, 0.f).Vector();
	const float FirstStrike = M.Strikes[0].Time;
	if (Target)
	{
		const float Dist = FVector::Dist2D(Target->GetActorLocation(), Ch->GetActorLocation());
		// Stand so the limb ends just inside the target's surface: never closer (no clipping through it), never so far the hit misses.
		const float TargetRadius = Target->GetSimpleCollisionRadius();
		const float Gap = FMath::Max(TargetRadius + MoveReach[FMath::Clamp(MoveIndex, 0, 6)] - 2.f, OwnRadius + TargetRadius + 12.f);
		LungeTotal = FMath::Clamp(Dist - Gap, -MaxStepBack, M.MaxLunge);
	}
	else
	{
		LungeTotal = M.MaxLunge * (Mag > 0.25f ? 0.35f : 0.2f);
	}
	LungeDone = 0.f;
	LungeStart = FMath::Max(M.Start, FirstStrike - 0.26f);
	LungeEnd = FirstStrike;
	FaceUntil = FirstStrike;
	CurEnd = FMath::Min(M.End, Clip->GetPlayLength() - 0.2f);
	CurLink = FMath::Min(M.Link, CurEnd);

	UAnimMontage* Montage = Anim->PlaySlotAnimationAsDynamicMontage(Clip, SlotName, 0.08f, 0.15f, AttackRate, 1, -1.f, M.Start);
	if (!Montage)
	{
		return false;
	}
	CurrentMontage = Montage;
	StanceMontage = nullptr;
	RelaxMontage = nullptr;
	CurrentMove = MoveIndex;
	Phase = EPhase::Attack;
	Buffered = -1;
	StanceTimer = 0.f;
	HitStopLeft = 0.f;
	CurRate = AttackRate;
	ChainMove = -1;
	StrikeStates.Reset();
	StrikeStates.SetNum(M.Strikes.Num());
	SetMoveLock(true);
	DebugLog(FString::Printf(TEXT("start %s (target %s)"), M.Name, Target ? *Target->GetName() : TEXT("none")));
	return true;
}

void UComboSubsystem::ProcessStrikes(float Pos, ACharacter* Ch, UAnimInstance* Anim)
{
	const FMove& M = Moves[CurrentMove];
	USkeletalMeshComponent* Mesh = Ch->GetMesh();
	UBlackFlashSubsystem* BF = GetWorld()->GetSubsystem<UBlackFlashSubsystem>();
	if (!Mesh || !BF)
	{
		return;
	}
	FCollisionObjectQueryParams Objects;
	Objects.AddObjectTypesToQuery(ECC_Pawn);
	Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
	Objects.AddObjectTypesToQuery(ECC_PhysicsBody);
	FCollisionQueryParams Params(SCENE_QUERY_STAT(ComboStrike), false, Ch);

	for (int32 i = 0; i < M.Strikes.Num(); ++i)
	{
		FStrikeState& S = StrikeStates[i];
		const FStrike& K = M.Strikes[i];
		if (S.bDone || Pos < K.Time - StrikeBefore)
		{
			continue;
		}
		if (Pos > K.Time + StrikeAfter)
		{
			S.bDone = true;
			continue;
		}
		const FVector Cur = Mesh->GetSocketLocation(K.Bone);
		if (!S.bHavePrev) { S.Prev = Cur; S.bHavePrev = true; }
		TArray<FHitResult> Hits;
		GetWorld()->SweepMultiByObjectType(Hits, S.Prev, Cur, FQuat::Identity, Objects, FCollisionShape::MakeSphere(K.Radius), Params);
		S.Prev = Cur;
		for (const FHitResult& Hit : Hits)
		{
			AActor* Target = Hit.GetActor();
			if (!Target || !SoulslikeUtil::IsHittable(Target) || S.Hit.Contains(Target))
			{
				continue;
			}
			S.Hit.Add(Target);
			const bool bLast = (i == M.Strikes.Num() - 1);
			const float Damage = SoulslikeUtil::GetPlayerMeleeDamage(Ch) * M.Damage * K.Weight;
			BF->ComboHit(Target, Damage, bLast ? M.Knock : M.Knock * 0.35f);
			// A freeze on impact and a camera jolt give the hit its weight (longer and harder on the last / heavy hits).
			HitStopLeft = bLast ? (M.Damage >= 1.5f ? 0.15f : 0.11f) : 0.065f;
			if (Shake) { Shake->Kick(bLast ? (M.Damage >= 1.5f ? 5.5f : 3.5f) : 1.6f); }
			Anim->Montage_SetPlayRate(CurrentMontage, 0.04f);
			CurRate = 0.04f;
			AddRecoil(Target, (Target->GetActorLocation() - Ch->GetActorLocation()).GetSafeNormal2D(), (bLast ? 1.f : 0.5f) * (M.Damage >= 1.5f ? 1.5f : 1.f));
			DebugLog(FString::Printf(TEXT("%s hit %s for %.1f"), M.Name, *Target->GetName(), Damage));
		}
	}
}

void UComboSubsystem::AddRecoil(AActor* Target, const FVector& Dir, float Strength)
{
	ACharacter* Ch = Cast<ACharacter>(Target);
	if (!Ch || !Ch->GetMesh()) { return; }
	for (FRecoil& R : Recoils)
	{
		if (R.Target.Get() == Ch)
		{
			R.Age = 0.f; R.Dir = Dir; R.Strength = FMath::Max(R.Strength * 0.6f, Strength);
			return;
		}
	}
	FRecoil R;
	R.Target = Ch;
	R.BaseLoc = Ch->GetMesh()->GetRelativeLocation();
	R.BaseRot = Ch->GetMesh()->GetRelativeRotation().Quaternion();
	R.Dir = Dir; R.Strength = Strength;
	Recoils.Add(R);
}

void UComboSubsystem::TickRecoils(float DeltaTime)
{
	constexpr float Duration = 0.42f;
	for (int32 i = Recoils.Num() - 1; i >= 0; --i)
	{
		FRecoil& R = Recoils[i];
		ACharacter* Ch = R.Target.Get();
		if (!Ch || !Ch->GetMesh()) { Recoils.RemoveAtSwap(i); continue; }
		R.Age += DeltaTime;
		USkeletalMeshComponent* Mesh = Ch->GetMesh();
		if (R.Age >= Duration)
		{
			Mesh->SetRelativeLocationAndRotation(R.BaseLoc, R.BaseRot);
			Recoils.RemoveAtSwap(i);
			continue;
		}
		const float X = R.Age / Duration;
		const float Env = X < 0.12f ? X / 0.12f : FMath::Exp(-(X - 0.12f) * 5.f);   // snaps back fast, eases out
		const float Wobble = 1.f + 0.18f * FMath::Sin(R.Age * 38.f) * (1.f - X);
		const FVector LocalDir = Ch->GetActorQuat().UnrotateVector(R.Dir);
		const FVector Axis = FVector::CrossProduct(FVector::UpVector, LocalDir).GetSafeNormal();
		const float Lean = FMath::DegreesToRadians(10.f * R.Strength * Env * Wobble);
		const FVector Push = LocalDir * (9.f * R.Strength * Env);
		Mesh->SetRelativeLocationAndRotation(R.BaseLoc + Push, FQuat(Axis, Lean) * R.BaseRot);
	}
}

void UComboSubsystem::TickAttack(float DeltaTime, ACharacter* Ch, UAnimInstance* Anim, float MoveMag)
{
	UAnimMontage* Mon = CurrentMontage;
	if (!Mon || !Anim->Montage_IsActive(Mon))
	{
		// The clip ran out (or something else took the slot). A press made meanwhile still starts its attack.
		const int32 Key = Buffered;
		FinishAttack(Ch, Anim, false);
		if (Key >= 0) { StartMove(Roots[Key]); }
		return;
	}
	const FMove& M = Moves[CurrentMove];
	const float Pos = Anim->Montage_GetPosition(Mon);

	if (HitStopLeft > 0.f)
	{
		HitStopLeft -= DeltaTime;
		if (HitStopLeft <= 0.f) { CurRate = -1.f; }
	}
	if (HitStopLeft <= 0.f)
	{
		// Whip into each strike: the limb speeds up as it approaches the target, then the hit-stop bites.
		bool bFast = false;
		for (int32 i = 0; i < M.Strikes.Num(); ++i)
		{
			const float T = M.Strikes[i].Time;
			if (!StrikeStates[i].bDone && Pos > T - 0.22f && Pos < T + 0.03f) { bFast = true; break; }
		}
		const float Want = AttackRate * (bFast ? 1.45f : 1.f);
		if (!FMath::IsNearlyEqual(Want, CurRate, 0.01f))
		{
			Anim->Montage_SetPlayRate(Mon, Want);
			CurRate = Want;
		}
	}

	// Turn towards the target before the first strike lands.
	if (bFace && Pos < FaceUntil)
	{
		FRotator R = Ch->GetActorRotation();
		R.Yaw = FMath::FixedTurn(R.Yaw, FacingYaw, 1080.f * DeltaTime);
		Ch->SetActorRotation(R);
	}
	// Step in during the wind-up.
	if (LungeTotal > 0.f && Pos > LungeStart && LungeEnd > LungeStart)
	{
		const float A = FMath::Clamp((Pos - LungeStart) / (LungeEnd - LungeStart), 0.f, 1.f);
		const float Want = LungeTotal * A * A * (3.f - 2.f * A);
		const float Delta = Want - LungeDone;
		if (FMath::Abs(Delta) > 0.01f)
		{
			Ch->AddActorWorldOffset(LungeDir * Delta, true);
			LungeDone = Want;
		}
	}

	ProcessStrikes(Pos, Ch, Anim);

	if (Pos >= CurLink && bMoveLocked)
	{
		SetMoveLock(false);
	}

	if (Buffered >= 0)
	{
		const int32 Next = M.Next[Buffered];
		// With no branch for that button the press waits for the end of the attack and starts a fresh combo.
		const float Need = Next >= 0 ? CurLink : CurEnd;
		if (Pos >= Need)
		{
			const int32 Key = Buffered;
			const int32 Index = Next >= 0 ? Next : Roots[Key];
			if (!StartMove(Index)) { Buffered = -1; }
			return;
		}
	}
	else if (Pos >= CurLink && MoveMag > 0.5f)
	{
		// The stick cancels the recovery into movement.
		DebugLog(TEXT("cancelled into movement"));
		Phase = EPhase::Stance;
		StanceTimer = 0.f;
		ChainMove = -1;
		CurrentMove = -1;
		SetMoveLock(false);
		Anim->Montage_Stop(0.2f, Mon);
		return;
	}

	if (Pos >= CurEnd)
	{
		FinishAttack(Ch, Anim, true);
	}
}

void UComboSubsystem::FinishAttack(ACharacter* Ch, UAnimInstance* Anim, bool bPlayStance)
{
	DebugLog(TEXT("attack finished, holding stance"));
	ChainMove = CurrentMove;
	ChainExpire = GetWorld()->GetTimeSeconds() + ChainGrace;
	CurrentMove = -1;
	Phase = EPhase::Stance;
	StanceTimer = 0.f;
	Buffered = -1;
	SetMoveLock(false);
	if (bPlayStance)
	{
		float Mag = 0.f;
		GetMoveInputWorld(Mag);
		if (Mag < 0.15f && Ch->GetVelocity().Size2D() < 40.f)
		{
			PlayStance(Anim);
		}
		else if (CurrentMontage)
		{
			Anim->Montage_Stop(0.25f, CurrentMontage);
		}
	}
}

void UComboSubsystem::PlayStance(UAnimInstance* Anim)
{
	UAnimSequence* Clip = GetClip(StanceClip);
	if (!Clip)
	{
		return;
	}
	// 600 loops of the 1 s clip (played at half speed, so 2 s per cycle): far longer than the stance can last.
	StanceMontage = Anim->PlaySlotAnimationAsDynamicMontage(Clip, SlotName, 0.25f, 0.25f, 0.5f, 600, -1.f, 0.f);
}

void UComboSubsystem::StartRelax(UAnimInstance* Anim)
{
	DebugLog(TEXT("relaxing to idle"));
	UAnimSequence* Clip = GetClip(RelaxClip);
	Phase = EPhase::Relax;
	StanceMontage = nullptr;
	ChainMove = -1;
	RelaxMontage = Clip ? Anim->PlaySlotAnimationAsDynamicMontage(Clip, SlotName, 0.20f, 0.25f, 1.1f, 1, -1.f, 0.f) : nullptr;
	if (!RelaxMontage)
	{
		Phase = EPhase::Idle;
	}
}

void UComboSubsystem::TickStance(float DeltaTime, ACharacter* Ch, UAnimInstance* Anim, float MoveMag)
{
	StanceTimer += DeltaTime;
	const bool bStanding = MoveMag < 0.15f && Ch->GetVelocity().Size2D() < 40.f;
	const bool bStanceOn = StanceMontage && Anim->Montage_IsActive(StanceMontage);
	if (bStanding && !bStanceOn && !Anim->IsAnyMontagePlaying())
	{
		PlayStance(Anim);
	}
	else if (!bStanding && bStanceOn)
	{
		Anim->Montage_Stop(0.2f, StanceMontage);
	}
	if (StanceTimer >= CVarComboStanceTime.GetValueOnGameThread())
	{
		if (bStanding)
		{
			StartRelax(Anim);
		}
		else
		{
			DebugLog(TEXT("stance ended while moving"));
			Phase = EPhase::Idle;
			ChainMove = -1;
		}
	}
}

void UComboSubsystem::ResetAll(UAnimInstance* Anim)
{
	if (Anim)
	{
		if (CurrentMontage && Anim->Montage_IsActive(CurrentMontage)) { Anim->Montage_Stop(0.1f, CurrentMontage); }
		if (StanceMontage && Anim->Montage_IsActive(StanceMontage)) { Anim->Montage_Stop(0.1f, StanceMontage); }
		if (RelaxMontage && Anim->Montage_IsActive(RelaxMontage)) { Anim->Montage_Stop(0.1f, RelaxMontage); }
	}
	SetMoveLock(false);
	Phase = EPhase::Idle;
	CurrentMove = -1;
	Buffered = -1;
	ChainMove = -1;
	CurrentMontage = nullptr;
	StanceMontage = nullptr;
	RelaxMontage = nullptr;
}

void UComboSubsystem::Tick(float DeltaTime)
{
	TickRecoils(DeltaTime);
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (PC && PC != BoundController.Get() && PC->IsLocalController())
	{
		BindInput(PC);
	}
	if (PC && PC->IsLocalController())
	{
		PollPad(PC);
		if (!Shake && PC->PlayerCameraManager)
		{
			Shake = Cast<UComboShakeModifier>(PC->PlayerCameraManager->AddNewCameraModifier(UComboShakeModifier::StaticClass()));
		}
	}
	ACharacter* Ch = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	UAnimInstance* Anim = (Ch && Ch->GetMesh()) ? Ch->GetMesh()->GetAnimInstance() : nullptr;
	if (Phase == EPhase::Idle)
	{
		return;
	}
	if (!Ch || !Anim)
	{
		ResetAll(Anim);
		return;
	}

	// Jumping, flying, a Fist Barrage or the system being switched off ends everything at once.
	const UCharacterMovementComponent* Move = Ch->GetCharacterMovement();
	const UFistBarrageSubsystem* Fist = GetWorld()->GetSubsystem<UFistBarrageSubsystem>();
	if (CVarComboEnabled.GetValueOnGameThread() == 0 || !Move || !Move->IsMovingOnGround() || (Fist && Fist->IsCasting()))
	{
		DebugLog(TEXT("interrupted"));
		ResetAll(Anim);
		return;
	}

	float MoveMag = 0.f;
	GetMoveInputWorld(MoveMag);
	switch (Phase)
	{
	case EPhase::Attack:
		TickAttack(DeltaTime, Ch, Anim, MoveMag);
		break;
	case EPhase::Stance:
		TickStance(DeltaTime, Ch, Anim, MoveMag);
		break;
	case EPhase::Relax:
		if (!RelaxMontage || !Anim->Montage_IsActive(RelaxMontage))
		{
			Phase = EPhase::Idle;
		}
		else if (MoveMag > 0.3f)
		{
			Anim->Montage_Stop(0.2f, RelaxMontage);
			Phase = EPhase::Idle;
		}
		break;
	default:
		break;
	}
}









