#include "LockOnSubsystem.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Components/InputComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "UObject/ConstructorHelpers.h"

static TAutoConsoleVariable<int32> CVarLockEnabled(
	TEXT("lock.Enabled"), 1,
	TEXT("1 = target lock-on available (Tab / Middle Mouse / Right Stick click), 0 = disabled."),
	ECVF_Default);

static TAutoConsoleVariable<float> CVarCamScale(
	TEXT("cam.DistanceScale"), 1.5f,
	TEXT("Multiplier on the follow camera distance (spring arm length). 1 = original, 1.5 = a bit further back."),
	ECVF_Default);

namespace
{
	constexpr float LockRange = 1800.f;      // how far a new lock can be acquired
	constexpr float KeepRange = 2600.f;      // beyond this the lock drops
	constexpr float AcquireAngle = 65.f;     // degrees from the camera centre
	constexpr float LoseSightSeconds = 1.5f;
}

// ---------------------------------------------------------------------------------------------
// Marker
// ---------------------------------------------------------------------------------------------

ALockOnMarker::ALockOnMarker()
{
	PrimaryActorTick.bCanEverTick = false;
	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeFinder(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereFinder(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> MatFinder(TEXT("/Engine/EngineDebugMaterials/M_SimpleUnlitTranslucent.M_SimpleUnlitTranslucent"));

	auto MakeComp = [&](const TCHAR* Name, UStaticMesh* Mesh)
	{
		UStaticMeshComponent* C = CreateDefaultSubobject<UStaticMeshComponent>(Name);
		C->SetupAttachment(Root);
		C->SetStaticMesh(Mesh);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCastShadow(false);
		C->SetCanEverAffectNavigation(false);
		C->SetUsingAbsoluteLocation(true);
		C->SetUsingAbsoluteRotation(true);
		C->SetUsingAbsoluteScale(true);
		if (MatFinder.Succeeded()) { C->SetMaterial(0, MatFinder.Object); }
		return C;
	};
	for (int32 i = 0; i < 4; ++i)
	{
		Edges.Add(MakeComp(*FString::Printf(TEXT("Edge%d"), i), CubeFinder.Object));
	}
	Dot = MakeComp(TEXT("Dot"), SphereFinder.Object);
}

void ALockOnMarker::SetShown(bool bShown)
{
	SetActorHiddenInGame(!bShown);
}

void ALockOnMarker::Place(const FVector& TargetPoint, const FVector& CameraLocation, float Time)
{
	if (!MID)
	{
		if (UMaterialInterface* Base = Dot->GetMaterial(0))
		{
			MID = UMaterialInstanceDynamic::Create(Base, this);
			MID->SetVectorParameterValue(TEXT("Color"), FLinearColor(7.f, 0.35f, 0.25f, 0.95f));
			for (UStaticMeshComponent* E : Edges) { E->SetMaterial(0, MID); }
			Dot->SetMaterial(0, MID);
		}
	}

	const FVector ToCam = CameraLocation - TargetPoint;
	const float Dist = ToCam.Size();
	const FVector Face = ToCam.GetSafeNormal();
	// Float in front of the target so the body never hides it, and keep a constant on-screen size.
	const FVector Centre = TargetPoint + Face * FMath::Min(80.f, Dist * 0.3f);
	const float S = 24.f * FMath::Clamp(Dist / 600.f, 0.8f, 3.5f) * (1.f + 0.08f * FMath::Sin(Time * 6.f));

	FVector Right = FVector::CrossProduct(FVector::UpVector, Face).GetSafeNormal();
	if (Right.IsNearlyZero()) { Right = FVector::RightVector; }
	const FVector Up = FVector::CrossProduct(Face, Right);
	// Slow spin of the diamond in the view plane.
	const float Ang = Time * 1.4f;
	const FVector R = Right * FMath::Cos(Ang) + Up * FMath::Sin(Ang);
	const FVector U = -Right * FMath::Sin(Ang) + Up * FMath::Cos(Ang);

	const FVector Corners[4] = { Centre + R * S, Centre + U * S, Centre - R * S, Centre - U * S };
	const float Thick = S * 0.09f;
	for (int32 i = 0; i < 4; ++i)
	{
		const FVector A = Corners[i], B = Corners[(i + 1) % 4];
		const FVector Axis = B - A;
		Edges[i]->SetWorldLocationAndRotation((A + B) * 0.5f, FRotationMatrix::MakeFromXZ(Axis.GetSafeNormal(), Face).ToQuat());
		Edges[i]->SetWorldScale3D(FVector(Axis.Size() / 100.f, Thick / 100.f, Thick / 100.f));
	}
	Dot->SetWorldLocation(Centre);
	Dot->SetWorldScale3D(FVector(S * 0.22f / 100.f));
}

// ---------------------------------------------------------------------------------------------
// Subsystem
// ---------------------------------------------------------------------------------------------

bool ULockOnSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld();
}

TStatId ULockOnSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(ULockOnSubsystem, STATGROUP_Tickables);
}

void ULockOnSubsystem::Deinitialize()
{
	ClearTarget();
	Super::Deinitialize();
}

bool ULockOnSubsystem::IsLockable(const AActor* Actor)
{
	if (!Actor || Actor->IsHidden() || Actor->IsActorBeingDestroyed())
	{
		return false;
	}
	if (const APawn* Pawn = Cast<APawn>(Actor))
	{
		if (Pawn->IsPlayerControlled()) { return false; }
		if (const ACharacter* Ch = Cast<ACharacter>(Pawn))
		{
			// A ragdolled body is a dead body.
			if (Ch->GetMesh() && Ch->GetMesh()->IsSimulatingPhysics()) { return false; }
		}
		return true;
	}
	return Actor->GetClass()->GetName().StartsWith(TEXT("BP_Combat_Dummy"));
}

FVector ULockOnSubsystem::GetAimPoint(const AActor* Actor) const
{
	return Actor->GetActorLocation() + FVector(0.f, 0.f, 20.f);
}

bool ULockOnSubsystem::HasLineOfSight(const FVector& From, const AActor* Actor) const
{
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	FCollisionQueryParams Params(SCENE_QUERY_STAT(LockOnLOS), false, PC ? PC->GetPawn() : nullptr);
	Params.AddIgnoredActor(Actor);
	FHitResult Hit;
	return !GetWorld()->LineTraceSingleByChannel(Hit, From, GetAimPoint(Actor), ECC_Visibility, Params);
}

void ULockOnSubsystem::GatherCandidates(TArray<FCandidate>& Out, float MaxAngleDeg, float MaxDistance) const
{
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const APawn* Player = PC ? PC->GetPawn() : nullptr;
	if (!Player)
	{
		return;
	}
	FVector CamLoc; FRotator CamRot;
	PC->GetPlayerViewPoint(CamLoc, CamRot);
	const FVector CamFwd = CamRot.Vector();
	const FVector CamRight = FRotationMatrix(CamRot).GetScaledAxis(EAxis::Y);

	auto Consider = [&](AActor* Actor)
	{
		if (!IsLockable(Actor)) { return; }
		const FVector P = GetAimPoint(Actor);
		const float Dist = FVector::Dist(P, Player->GetActorLocation());
		if (Dist > MaxDistance) { return; }
		const FVector Dir = (P - CamLoc).GetSafeNormal();
		const float Angle = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(CamFwd, Dir), -1.f, 1.f)));
		if (Angle > MaxAngleDeg || !HasLineOfSight(CamLoc, Actor)) { return; }
		Out.Add({ Actor, Angle + Dist / 100.f, static_cast<float>(FVector::DotProduct(Dir, CamRight)) });
	};
	for (TActorIterator<APawn> It(GetWorld()); It; ++It) { Consider(*It); }
	for (TActorIterator<AActor> It(GetWorld()); It; ++It)
	{
		if (!Cast<APawn>(*It)) { Consider(*It); }
	}
}

void ULockOnSubsystem::SetTarget(AActor* NewTarget)
{
	Target = NewTarget;
	LostSightTime = 0.f;
	if (!Marker)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Marker = GetWorld()->SpawnActor<ALockOnMarker>(ALockOnMarker::StaticClass(), FTransform::Identity, Params);
	}
	if (Marker) { Marker->SetShown(NewTarget != nullptr); }
}

void ULockOnSubsystem::ClearTarget()
{
	Target = nullptr;
	if (Marker)
	{
		Marker->Destroy();
		Marker = nullptr;
	}
}

void ULockOnSubsystem::Toggle()
{
	if (CVarLockEnabled.GetValueOnGameThread() == 0) { return; }
	if (Target.IsValid())
	{
		ClearTarget();
		return;
	}
	TArray<FCandidate> Candidates;
	GatherCandidates(Candidates, AcquireAngle, LockRange);
	if (Candidates.IsEmpty()) { return; }
	Candidates.Sort([](const FCandidate& A, const FCandidate& B) { return A.Score < B.Score; });
	SetTarget(Candidates[0].Actor);
}

void ULockOnSubsystem::Cycle(int32 Direction)
{
	if (CVarLockEnabled.GetValueOnGameThread() == 0 || !Target.IsValid()) { return; }
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	FVector CamLoc; FRotator CamRot;
	PC->GetPlayerViewPoint(CamLoc, CamRot);
	const FVector CamRight = FRotationMatrix(CamRot).GetScaledAxis(EAxis::Y);
	const float CurrentSide = FVector::DotProduct((GetAimPoint(Target.Get()) - CamLoc).GetSafeNormal(), CamRight);

	TArray<FCandidate> Candidates;
	GatherCandidates(Candidates, 100.f, LockRange + 400.f);
	AActor* Best = nullptr;
	float BestGap = TNumericLimits<float>::Max();
	for (const FCandidate& C : Candidates)
	{
		if (C.Actor == Target.Get()) { continue; }
		const float Gap = (C.Side - CurrentSide) * Direction; // positive = lies in the requested direction
		if (Gap > 0.f && Gap < BestGap) { BestGap = Gap; Best = C.Actor; }
	}
	if (Best) { SetTarget(Best); }
}

void ULockOnSubsystem::Tick(float DeltaTime)
{
	APlayerController* PC = GetWorld()->GetFirstPlayerController();

	// (Re)bind input whenever the local player controller changes.
	if (PC && PC != BoundController.Get() && PC->IsLocalController())
	{
		if (BoundInput && BoundController.IsValid()) { BoundController->PopInputComponent(BoundInput); }
		BoundInput = NewObject<UInputComponent>(PC, TEXT("LockOnInput"));
		BoundInput->Priority = 10;
		BoundInput->bBlockInput = false;
		BoundInput->BindKey(EKeys::Tab, IE_Pressed, this, &ULockOnSubsystem::Toggle);
		BoundInput->BindKey(EKeys::MiddleMouseButton, IE_Pressed, this, &ULockOnSubsystem::Toggle);
		BoundInput->BindKey(EKeys::Gamepad_RightThumbstick, IE_Pressed, this, &ULockOnSubsystem::Toggle);
		BoundInput->BindKey(EKeys::MouseScrollUp, IE_Pressed, this, &ULockOnSubsystem::CycleRight);
		BoundInput->BindKey(EKeys::MouseScrollDown, IE_Pressed, this, &ULockOnSubsystem::CycleLeft);
		BoundInput->BindKey(EKeys::Gamepad_DPad_Right, IE_Pressed, this, &ULockOnSubsystem::CycleRight);
		BoundInput->BindKey(EKeys::Gamepad_DPad_Left, IE_Pressed, this, &ULockOnSubsystem::CycleLeft);
		PC->PushInputComponent(BoundInput);
		BoundController = PC;
	}

	// Follow camera: pull back by cam.DistanceScale so the surroundings stay in view.
	if (APawn* Pawn = PC ? PC->GetPawn() : nullptr)
	{
		if (USpringArmComponent* Arm = Pawn->FindComponentByClass<USpringArmComponent>())
		{
			if (CameraPawn.Get() != Pawn)
			{
				CameraPawn = Pawn;
				OriginalArmLength = Arm->TargetArmLength;
			}
			const float WantLen = OriginalArmLength * FMath::Max(0.1f, CVarCamScale.GetValueOnGameThread());
			Arm->TargetArmLength = FMath::FInterpTo(Arm->TargetArmLength, WantLen, FMath::Min(static_cast<float>(FApp::GetDeltaTime()), 0.1f), 4.f);
		}
	}

	AActor* Locked = Target.Get();
	if (!Locked) { return; }

	APawn* Player = PC ? PC->GetPawn() : nullptr;
	if (!Player || !IsLockable(Locked) || CVarLockEnabled.GetValueOnGameThread() == 0)
	{
		ClearTarget();
		return;
	}
	if (FVector::Dist(Locked->GetActorLocation(), Player->GetActorLocation()) > KeepRange)
	{
		ClearTarget();
		return;
	}

	// Real-time step so the camera stays responsive while time is slowed (hit-stop, Judgement Cut).
	const float Real = FMath::Min(static_cast<float>(FApp::GetDeltaTime()), 0.1f);
	Clock += Real;

	FVector CamLoc; FRotator CamRot;
	PC->GetPlayerViewPoint(CamLoc, CamRot);

	// Drop the lock after losing sight for a while.
	if (HasLineOfSight(CamLoc, Locked)) { LostSightTime = 0.f; }
	else if ((LostSightTime += Real) > LoseSightSeconds) { ClearTarget(); return; }

	// Camera: swing sideways to keep the target in front of you, smoothly. Pitch is never touched,
	// so looking up or down stays entirely in the player's hands.
	const FVector Aim = GetAimPoint(Locked);
	const FRotator Want = (Aim - (Player->GetActorLocation() + FVector(0, 0, 60.f))).Rotation();
	const FRotator CurRot = PC->GetControlRotation();
	const float YawDelta = FRotator::NormalizeAxis(Want.Yaw - CurRot.Yaw);
	const float Smoothing = 1.f - FMath::Exp(-3.5f * Real);                        // exponential ease, no snapping
	const float MaxStep = 200.f * Real;                                            // and never faster than 200 deg/s
	const float YawStep = FMath::Clamp(YawDelta * Smoothing, -MaxStep, MaxStep);
	PC->SetControlRotation(FRotator(CurRot.Pitch, CurRot.Yaw + YawStep, CurRot.Roll));

	// Body: face the target while standing still or punching; free movement keeps the Blueprint's own turning.
	const ACharacter* Ch = Cast<ACharacter>(Player);
	bool bAttacking = false;
	if (Ch && Ch->GetMesh() && Ch->GetMesh()->GetAnimInstance())
	{
		if (const UAnimMontage* M = Ch->GetMesh()->GetAnimInstance()->GetCurrentActiveMontage())
		{
			bAttacking = M->GetName().Contains(TEXT("Attack"));
		}
	}
	if (bAttacking || Player->GetVelocity().SizeSquared2D() < FMath::Square(50.f))
	{
		const float Yaw = FMath::FixedTurn(Player->GetActorRotation().Yaw, Want.Yaw, 540.f * Real);
		Player->SetActorRotation(FRotator(0.f, Yaw, 0.f));
	}

	if (Marker)
	{
		Marker->SetShown(true);
		Marker->Place(Aim, CamLoc, Clock);
	}
}
