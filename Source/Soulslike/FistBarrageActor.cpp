#include "FistBarrageActor.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "LockOnSubsystem.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "SoulslikeDamageTypes.h"
#include "SoulslikeUtil.h"
#include "UObject/ConstructorHelpers.h"

namespace FB
{
	// Spirit-fist palette: the Black Flash scheme (black core, red lightning). Values above 1 make the unlit material bloom.
	static const FLinearColor Black(0.f, 0.f, 0.f, 1.f);
	static const FLinearColor Red(1.00f, 0.06f, 0.05f, 1.f);
	static const FLinearColor HotRed(1.00f, 0.30f, 0.25f, 1.f);
	static const FLinearColor Crimson(0.22f, 0.00f, 0.01f, 1.f);

	static float EaseOut(float X) { X = FMath::Clamp(X, 0.f, 1.f); return 1.f - FMath::Cube(1.f - X); }

	/** Size of one real fist is about 14 cm; spirit fists are 3-5x that. One "unit" below = 50 cm. */
	static constexpr float U = 50.f;

	// Root motion of the backflip animation (cm, relative to the start), one value per frame at 30 fps.
	// Forward is negative: the caster travels straight backwards. Extracted from A_FistBarrage_BackflipHikite.
	static const float RootY[] = {
		0.0f, -0.5f, -2.0f, -3.4f, -5.1f, -7.1f, -9.5f, -12.1f, -14.8f, -17.7f, -20.2f, -22.1f, -23.5f, -24.8f, -26.2f,
		-27.7f, -29.0f, -28.8f, -27.9f, -27.5f, -27.6f, -27.0f, -30.7f, -38.2f, -46.8f, -54.5f, -60.5f, -65.6f, -71.5f,
		-78.6f, -84.6f, -90.9f, -98.9f, -110.7f, -127.3f, -146.2f, -165.6f, -183.4f, -199.9f, -213.9f, -225.9f, -237.3f,
		-248.0f, -257.3f, -264.7f, -270.0f, -274.0f, -276.9f, -278.8f, -280.1f, -280.7f, -280.5f, -279.7f, -278.2f, -277.7f,
		-277.3f, -277.3f, -277.5f, -278.1f, -278.9f, -279.9f, -280.9f, -281.8f, -282.8f, -283.9f, -284.9f, -286.0f, -287.2f,
		-288.4f, -289.5f, -290.3f, -291.1f, -291.7f, -292.0f, -292.3f, -292.5f, -292.7f, -292.9f, -293.1f, -293.4f, -293.7f,
		-294.0f, -294.4f, -294.8f, -295.1f, -295.4f, -295.6f, -295.9f, -296.1f, -296.3f, -296.5f };
	// Jump arc (cm) for frames 20..42; zero elsewhere.
	static const float RootZArc[] = {
		8.8f, 16.8f, 24.1f, 30.6f, 36.3f, 41.2f, 45.5f, 48.9f, 51.6f, 53.5f, 54.6f, 55.0f,
		54.6f, 53.5f, 51.6f, 48.9f, 45.5f, 41.2f, 36.3f, 30.6f, 24.1f, 16.8f, 8.8f };

	static float RootZ(int32 Frame)
	{
		const int32 I = Frame - 20;
		return (I >= 0 && I < static_cast<int32>(UE_ARRAY_COUNT(RootZArc))) ? RootZArc[I] : 0.f;
	}

	static void SampleRoot(float Seconds, float& OutY, float& OutZ)
	{
		const int32 Count = static_cast<int32>(UE_ARRAY_COUNT(RootY));
		const float F = FMath::Clamp(Seconds * 30.f, 0.f, static_cast<float>(Count - 1));
		const int32 I0 = FMath::FloorToInt(F);
		const int32 I1 = FMath::Min(I0 + 1, Count - 1);
		const float A = F - I0;
		OutY = FMath::Lerp(RootY[I0], RootY[I1], A);
		OutZ = FMath::Lerp(RootZ(I0), RootZ(I1), A);
	}
}

AFistBarrageActor::AFistBarrageActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeFinder(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> ConeFinder(TEXT("/Engine/BasicShapes/Cone.Cone"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereFinder(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderFinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> MatFinder(TEXT("/Engine/EngineDebugMaterials/M_SimpleUnlitTranslucent.M_SimpleUnlitTranslucent"));
	CubeMesh = CubeFinder.Object;
	ConeMesh = ConeFinder.Object;
	SphereMesh = SphereFinder.Object;
	CylinderMesh = CylinderFinder.Object;
	FxMaterial = MatFinder.Object;
}

// ---------------------------------------------------------------------------------------------
// Caster control
// ---------------------------------------------------------------------------------------------

void AFistBarrageActor::SetInputLocked(bool bLocked)
{
	APlayerController* PC = CasterPC.Get();
	if (!PC || !Caster || bInputDisabled == bLocked)
	{
		return;
	}
	if (bLocked) { Caster->DisableInput(PC); } else { Caster->EnableInput(PC); }
	bInputDisabled = bLocked;
}

void AFistBarrageActor::FreezeCaster()
{
	if (ACharacter* Ch = Cast<ACharacter>(Caster))
	{
		if (UCharacterMovementComponent* Move = Ch->GetCharacterMovement())
		{
			SavedMoveMode = Move->MovementMode;
			SavedCustomMode = Move->CustomMovementMode;
			Move->StopMovementImmediately();
			Move->DisableMovement();
			bCasterFrozen = true;
		}
	}
}

void AFistBarrageActor::ThawCaster()
{
	if (!bCasterFrozen)
	{
		return;
	}
	bCasterFrozen = false;
	if (const ACharacter* Ch = Cast<ACharacter>(Caster))
	{
		if (UCharacterMovementComponent* Move = Ch->GetCharacterMovement())
		{
			Move->StopMovementImmediately();
			Move->SetMovementMode(SavedMoveMode, SavedCustomMode);
		}
	}
}

// ---------------------------------------------------------------------------------------------
// Targets
// ---------------------------------------------------------------------------------------------

void AFistBarrageActor::GatherTargets(const FVector& Point, float Radius, TArray<AActor*>& Out) const
{
	for (TActorIterator<AActor> It(GetWorld()); It; ++It)
	{
		AActor* Actor = *It;
		if (Actor == Caster || !Actor->CanBeDamaged() || Actor->IsHidden())
		{
			continue;
		}
		const APawn* Pawn = Cast<APawn>(Actor);
		const bool bEnemy = Pawn && !Pawn->IsPlayerControlled();
		const FString ClassName = Actor->GetClass()->GetName();
		const bool bProp = !Pawn && (ClassName.StartsWith(TEXT("BP_Combat_Dummy")) || ClassName.StartsWith(TEXT("BP_Combat_DamageableBox")));
		if (!bEnemy && !bProp)
		{
			continue;
		}
		const FBox Box = Actor->GetComponentsBoundingBox();
		const float DistSq = Box.IsValid ? Box.ComputeSquaredDistanceToPoint(Point) : FVector::DistSquared(Actor->GetActorLocation(), Point);
		if (DistSq <= FMath::Square(Radius))
		{
			Out.Add(Actor);
		}
	}
}

AActor* AFistBarrageActor::PickTarget() const
{
	if (const ULockOnSubsystem* Lock = GetWorld()->GetSubsystem<ULockOnSubsystem>())
	{
		if (AActor* Locked = Lock->GetTarget())
		{
			return Locked;
		}
	}
	// Otherwise whatever is nearest in front of the camera.
	FVector CamForward = Caster->GetActorForwardVector();
	if (const APlayerController* PC = CasterPC.Get())
	{
		CamForward = FRotator(0.f, PC->GetControlRotation().Yaw, 0.f).Vector();
	}
	TArray<AActor*> Nearby;
	GatherTargets(Caster->GetActorLocation(), 2500.f, Nearby);
	AActor* Best = nullptr;
	float BestScore = TNumericLimits<float>::Max();
	for (AActor* A : Nearby)
	{
		const FVector D = A->GetActorLocation() - Caster->GetActorLocation();
		const float Facing2D = FVector::DotProduct(D.GetSafeNormal2D(), CamForward);
		if (Facing2D < 0.4f) { continue; }
		const float Score = D.Size() / Facing2D;
		if (Score < BestScore) { BestScore = Score; Best = A; }
	}
	return Best;
}

FVector AFistBarrageActor::HandLocation(bool bRight) const
{
	if (const ACharacter* Ch = Cast<ACharacter>(Caster))
	{
		if (const USkeletalMeshComponent* Mesh = Ch->GetMesh())
		{
			const FName Bone = bRight ? FName(TEXT("hand_r")) : FName(TEXT("hand_l"));
			if (Mesh->DoesSocketExist(Bone))
			{
				return Mesh->GetSocketLocation(Bone);
			}
		}
	}
	return Caster->GetActorLocation() + Facing * 40.f + FVector(0.f, 0.f, 10.f);
}

// ---------------------------------------------------------------------------------------------
// Sequence
// ---------------------------------------------------------------------------------------------

void AFistBarrageActor::Begin(APawn* InCaster)
{
	Caster = InCaster;
	CasterPC = InCaster ? Cast<APlayerController>(InCaster->GetController()) : nullptr;
	if (!Caster || !SphereMesh || !FxMaterial)
	{
		Destroy();
		return;
	}

	StartLocation = Caster->GetActorLocation();
	MeleeDamage = SoulslikeUtil::GetPlayerMeleeDamage(Caster);

	// The caster turns to face the enemy, then flips away from it.
	AimTarget = PickTarget();
	FVector Dir = Caster->GetActorForwardVector();
	if (const APlayerController* PC = CasterPC.Get())
	{
		Dir = FRotator(0.f, PC->GetControlRotation().Yaw, 0.f).Vector();
	}
	if (const AActor* T = AimTarget.Get())
	{
		const FVector ToTarget = (T->GetActorLocation() - StartLocation).GetSafeNormal2D();
		if (!ToTarget.IsNearlyZero()) { Dir = ToTarget; }
	}
	Facing = Dir.GetSafeNormal2D();
	if (Facing.IsNearlyZero()) { Facing = FVector::ForwardVector; }
	Aim = Facing;
	Caster->SetActorRotation(Facing.Rotation());

	FreezeCaster();
	SetInputLocked(true);
	bSavedCanBeDamaged = Caster->CanBeDamaged();
	Caster->SetCanBeDamaged(false); // invulnerable for the whole skill

	if (const ACharacter* Ch = Cast<ACharacter>(Caster))
	{
		if (USkeletalMeshComponent* Mesh = Ch->GetMesh())
		{
			if (UAnimInstance* Anim = Mesh->GetAnimInstance())
			{
				UAnimSequence* Seq = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/FistBarrage/A_FistBarrage_BackflipHikite_InPlace.A_FistBarrage_BackflipHikite_InPlace"));
				if (Seq)
				{
					Montage = Anim->PlaySlotAnimationAsDynamicMontage(Seq, FName("DefaultSlot"), 0.12f, 0.35f, 1.f, 1, -1.f, 0.f);
				}
				else
				{
					UE_LOG(LogTemp, Warning, TEXT("FistBarrage: backflip animation asset not found"));
				}
			}
		}
	}

	Time = 0.f;
	Phase = EPhase::Running;
	SetActorTickEnabled(true);
	UE_LOG(LogTemp, Log, TEXT("FistBarrage: begin (target %s, animation %s)"), AimTarget.IsValid() ? *AimTarget->GetName() : TEXT("none"), Montage ? TEXT("playing") : TEXT("missing"));
}

void AFistBarrageActor::DriveCaster()
{
	if (!Caster || Time > DriveDuration + 0.1f)
	{
		return;
	}
	float Y, Z;
	FB::SampleRoot(FMath::Min(Time, DriveDuration), Y, Z);
	const FVector Loc = StartLocation + Facing * Y + FVector(0.f, 0.f, Z);
	Caster->SetActorLocation(Loc, true);
	Caster->SetActorRotation(Facing.Rotation());
}

void AFistBarrageActor::StartBarrage()
{
	bBarrageStarted = true;

	const FVector Origin = Caster->GetActorLocation();
	const AActor* Target = AimTarget.Get();
	if (Target)
	{
		TargetPoint = Target->GetActorLocation();
		const FVector ToTarget = (TargetPoint - Origin).GetSafeNormal2D();
		if (!ToTarget.IsNearlyZero()) { Aim = ToTarget; }
	}
	else
	{
		Aim = Facing;
		TargetPoint = Origin + Aim * 900.f;
	}
	const float TargetDist = FMath::Clamp(FVector::Dist2D(Origin, TargetPoint), 500.f, 2200.f);

	FCollisionQueryParams Params(SCENE_QUERY_STAT(FistBarrageGround), false, Caster);
	auto GroundAt = [&](const FVector& P)
	{
		FHitResult Hit;
		return GetWorld()->LineTraceSingleByChannel(Hit, P + FVector(0, 0, 400), P - FVector(0, 0, 1500), ECC_WorldStatic, Params)
			? Hit.ImpactPoint.Z : (Origin.Z - 90.f);
	};

	Plan.Reset();
	NextPlan = 0;
	for (int32 i = 0; i < NumFists; ++i)
	{
		FPlan P;
		const float K = static_cast<float>(i) / NumFists;
		P.Birth = BarrageStart + BarrageDuration * FMath::Pow(K, 0.85f); // the flurry speeds up
		P.bRightHand = (i % 2) == 0;
		P.bGoldBody = ((i / 2) % 2) == 1;
		P.Speed = FMath::FRandRange(3600.f, 4800.f);
		P.Scale = FMath::FRandRange(0.85f, 1.25f);
		P.Roll = FMath::FRandRange(-25.f, 25.f);
		{
			// Fists materialise in a line level with the caster, on both sides of the body.
			const FVector Right = FVector::CrossProduct(FVector::UpVector, Aim);
			const float Side = P.bRightHand ? 1.f : -1.f;
			P.Start = Origin + Right * Side * FMath::FRandRange(90.f, 300.f) + Aim * FMath::FRandRange(-60.f, 40.f) + FVector(0.f, 0.f, FMath::FRandRange(-40.f, 150.f));
		}

		FVector End;
		if ((i % 2) == 0 && Target)
		{
			// Half of the fists hammer the target itself.
			const FVector Jitter(FMath::FRandRange(-120.f, 120.f), FMath::FRandRange(-120.f, 120.f), FMath::FRandRange(-30.f, 90.f));
			End = TargetPoint + Jitter;
		}
		else
		{
			// The rest spread over a wedge in front of the caster.
			const float Yaw = FMath::FRandRange(-34.f, 34.f);
			const float Dist = FMath::Clamp(TargetDist * FMath::FRandRange(0.6f, 1.3f), 500.f, 2400.f);
			FVector Pt = Origin + FRotator(0.f, Yaw, 0.f).RotateVector(Aim) * Dist;
			Pt.Z = GroundAt(Pt) + FMath::FRandRange(30.f, 130.f);
			End = Pt;
		}
		P.End = End;
		Plan.Add(P);
	}

	UE_LOG(LogTemp, Log, TEXT("FistBarrage: barrage, %d fists, distance %.0f"), Plan.Num(), TargetDist);
}

AFistBarrageActor::FFist& AFistBarrageActor::SpawnFist(const FVector& Start, const FVector& End, float Birth, float Travel, float ScaleStart, float ScaleEnd, float Roll, bool bGoldBody, bool bFinal)
{
	using namespace FB;
	FFist& F = Fists.AddDefaulted_GetRef();
	F.Start = Start;
	F.End = End;
	F.Birth = Birth;
	F.Travel = FMath::Max(Travel, 0.1f);
	F.ScaleStart = ScaleStart;
	F.ScaleEnd = ScaleEnd;
	F.Roll = Roll;
	F.bFinal = bFinal;
	F.MainColor = bGoldBody ? Crimson : Black;
	F.AccentColor = bGoldBody ? HotRed : Red;

	F.Root = NewObject<USceneComponent>(this);
	F.Root->SetupAttachment(GetRootComponent());
	F.Root->RegisterComponent();

	F.MainMat = UMaterialInstanceDynamic::Create(FxMaterial, this);
	F.AccentMat = UMaterialInstanceDynamic::Create(FxMaterial, this);
	F.AuraMat = UMaterialInstanceDynamic::Create(FxMaterial, this);
	F.TrailMat = UMaterialInstanceDynamic::Create(FxMaterial, this);

	auto Add = [&](UStaticMesh* Mesh, UMaterialInstanceDynamic* Mat, const FVector& LocU, const FRotator& Rot, const FVector& ScaleU) -> UStaticMeshComponent*
	{
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
		C->SetStaticMesh(Mesh);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
		C->SetCastShadow(false);
		C->SetReceivesDecals(false);
		C->bAffectDynamicIndirectLighting = false;
		C->SetCanEverAffectNavigation(false);
		C->SetMobility(EComponentMobility::Movable);
		C->SetupAttachment(F.Root);
		C->RegisterComponent();
		C->SetRelativeLocationAndRotation(LocU * U, Rot);
		C->SetRelativeScale3D(ScaleU * (U / 100.f)); // engine primitives are 100 units; ScaleU is in fist units
		C->SetMaterial(0, Mat);
		return C;
	};

	// X = direction of travel, Y = right, Z = up. Fist is about 1 unit (50 cm) across.
	Add(SphereMesh, F.MainMat, FVector(0.f, 0.f, 0.f), FRotator::ZeroRotator, FVector(1.0f, 1.1f, 0.95f));            // back of the fist
	for (int32 i = 0; i < 4; ++i)                                                                                         // four knuckles
	{
		Add(SphereMesh, F.AccentMat, FVector(0.48f, -0.36f + 0.24f * i, 0.08f), FRotator::ZeroRotator, FVector(0.40f));
	}
	Add(SphereMesh, F.AccentMat, FVector(0.40f, 0.f, -0.30f), FRotator::ZeroRotator, FVector(0.28f, 1.0f, 0.28f));       // thumb across the fingers
	Add(CylinderMesh, F.TrailMat, FVector(-1.6f, 0.f, 0.f), FRotator(90.f, 0.f, 0.f), FVector(0.5f, 0.5f, 2.2f));        // trailing wake, constant width
	F.Aura = Add(SphereMesh, F.AuraMat, FVector::ZeroVector, FRotator::ZeroRotator, FVector(1.5f));

	if (bFinal)
	{
		F.RingMat = UMaterialInstanceDynamic::Create(FxMaterial, this);
		F.Ring = NewObject<UStaticMeshComponent>(this);
		F.Ring->SetStaticMesh(CylinderMesh);
		F.Ring->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		F.Ring->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
		F.Ring->SetCastShadow(false);
		F.Ring->SetCanEverAffectNavigation(false);
		F.Ring->SetMobility(EComponentMobility::Movable);
		F.Ring->SetupAttachment(GetRootComponent());
		F.Ring->RegisterComponent();
		F.Ring->SetMaterial(0, F.RingMat);
		F.Ring->SetVisibility(false);
	}
	return F;
}

void AFistBarrageActor::FireFinal()
{
	bFinalFired = true;
	const FVector Start = Caster->GetActorLocation() + FVector(0.f, 0.f, 260.f) - Aim * 60.f;
	FVector End = TargetPoint;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(FistBarrageFinal), false, Caster);
	FHitResult Hit;
	if (GetWorld()->LineTraceSingleByChannel(Hit, End + FVector(0, 0, 300), End - FVector(0, 0, 1500), ECC_WorldStatic, Params))
	{
		End.Z = Hit.ImpactPoint.Z + 90.f;
	}
	SpawnFist(Start, End, Time, FinalTravel, 3.4f, 3.4f, 0.f, false, true);
	UE_LOG(LogTemp, Log, TEXT("FistBarrage: final fist"));
}

void AFistBarrageActor::ApplyHit(const FVector& Point, float Radius, float Damage, bool bHeavy)
{
	TArray<AActor*> Targets;
	GatherTargets(Point, Radius, Targets);
	AController* CauserController = CasterPC.Get();
	for (AActor* A : Targets)
	{
		UGameplayStatics::ApplyDamage(A, Damage, CauserController, Caster, UFistBarrageDamageType::StaticClass());
		if (bHeavy)
		{
			if (ACharacter* Ch = Cast<ACharacter>(A))
			{
				const FVector Away = (Ch->GetActorLocation() - Caster->GetActorLocation()).GetSafeNormal2D();
				Ch->LaunchCharacter(Away * 650.f + FVector(0.f, 0.f, 380.f), true, true);
			}
		}
	}
}

void AFistBarrageActor::Impact(FFist& F)
{
	F.bImpacted = true;
	if (F.bFinal)
	{
		ApplyHit(F.End, 480.f, MeleeDamage * 4.f, true);
	}
	else
	{
		ApplyHit(F.End, 190.f, MeleeDamage * 0.30f, false);
	}
}

void AFistBarrageActor::UpdateFist(FFist& F)
{
	using namespace FB;
	if (F.bHidden || !F.Root)
	{
		return;
	}
	const float T = Time - F.Birth;
	if (T < 0.f)
	{
		return;
	}

	const FVector Dir = (F.End - F.Start).GetSafeNormal();
	const FQuat Rot = FRotationMatrix::MakeFromX(Dir).ToQuat() * FQuat(FVector::XAxisVector, FMath::DegreesToRadians(F.Roll));
	const float GrowTime = F.bFinal ? F.Travel : 0.10f;
	const float Grow = EaseOut(T / GrowTime);
	float Scale = FMath::Lerp(F.ScaleStart, F.ScaleEnd, Grow);

	if (T < F.Travel)
	{
		const float Alpha = T / F.Travel;
		const FVector Pos = FMath::Lerp(F.Start, F.End, FMath::Pow(Alpha, 1.25f));
		F.Root->SetWorldLocationAndRotation(Pos, Rot);
		F.Root->SetWorldScale3D(FVector(Scale));
		const float In = FMath::Clamp(T / 0.08f, 0.f, 1.f);
		F.Aura->SetRelativeScale3D(FVector(1.5f * (U / 100.f)));
		F.MainMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(F.MainColor.R * 4.5f, F.MainColor.G * 4.5f, F.MainColor.B * 4.5f, 0.97f * In));
		F.AccentMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(F.AccentColor.R * 8.f, F.AccentColor.G * 8.f, F.AccentColor.B * 8.f, In));
		F.AuraMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(Red.R * 2.5f, Red.G * 2.5f, Red.B * 2.5f, 0.28f * In));
		F.TrailMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(Red.R * 3.f, Red.G * 3.f, Red.B * 3.f, 0.35f * In));
		return;
	}

	if (!F.bImpacted)
	{
		Impact(F);
	}
	const float Life = F.bFinal ? 0.6f : 0.22f;
	const float K = FMath::Clamp((T - F.Travel) / Life, 0.f, 1.f);
	if (K >= 1.f)
	{
		F.bHidden = true;
		F.Root->SetVisibility(false, true);
		if (F.Ring) { F.Ring->SetVisibility(false); }
		return;
	}
	const float Fade = 1.f - K;
	F.Root->SetWorldLocationAndRotation(F.End, Rot);
	F.Root->SetWorldScale3D(FVector(Scale));
	// The burst: the aura balloons outwards and fades, the fist itself dims.
	const float Burst = F.bFinal ? 7.f : 2.6f;
	F.Aura->SetRelativeScale3D(FVector(1.5f * (1.f + Burst * EaseOut(K)) * (U / 100.f)));
	F.MainMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(F.MainColor.R * 4.5f, F.MainColor.G * 4.5f, F.MainColor.B * 4.5f, 0.95f * Fade));
	F.AccentMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(F.AccentColor.R * 8.f, F.AccentColor.G * 8.f, F.AccentColor.B * 8.f, Fade));
	F.AuraMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(HotRed.R * 3.f, HotRed.G * 3.f, HotRed.B * 3.f, 0.45f * Fade));
	F.TrailMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(Red.R * 3.f, Red.G * 3.f, Red.B * 3.f, 0.35f * Fade));

	if (F.Ring)
	{
		// Shockwave ring on the ground for the heavy hit.
		const float D = FMath::Lerp(200.f, 1500.f, EaseOut(K));
		F.Ring->SetVisibility(true);
		F.Ring->SetWorldLocationAndRotation(F.End - FVector(0.f, 0.f, 80.f), FQuat::Identity);
		F.Ring->SetWorldScale3D(FVector(D / 100.f, D / 100.f, 0.03f));
		F.RingMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(Red.R * 4.f, Red.G * 4.f, Red.B * 4.f, 0.5f * Fade));
	}
}

void AFistBarrageActor::UpdateHandGlow()
{
	using namespace FB;
	if (HandGlow.Num() < 2)
	{
		return;
	}
	const float Since = Time - BarrageStart;
	const float In = EaseOut(Since / 0.25f);
	const float Out = 1.f - FMath::Clamp((Time - (BarrageStart + BarrageDuration + 0.5f)) / 0.3f, 0.f, 1.f);
	const float Level = In * Out;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const FLinearColor C = (Side == 0) ? Red : HotRed;
		const float Pulse = 0.85f + 0.2f * FMath::Sin(Time * 40.f + Side * 1.7f);
		HandGlow[Side]->SetVisibility(Level > 0.01f);
		HandGlow[Side]->SetWorldLocation(HandLocation(Side == 0) + Aim * 12.f);
		HandGlow[Side]->SetWorldScale3D(FVector(0.32f * Pulse * Level));
		HandGlowMat[Side]->SetVectorParameterValue(TEXT("Color"), FLinearColor(C.R * 6.f, C.G * 6.f, C.B * 6.f, 0.55f * Level));
	}
}

void AFistBarrageActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (Phase != EPhase::Running || !Caster)
	{
		return;
	}
	Time += FMath::Min(DeltaSeconds, 0.1f);

	DriveCaster();

	if (!bBarrageStarted && Time >= BarrageStart)
	{
		StartBarrage();
	}
	if (bBarrageStarted)
	{
		while (NextPlan < Plan.Num() && Time >= Plan[NextPlan].Birth)
		{
			const FPlan& P = Plan[NextPlan++];
			const float Travel = FVector::Dist(P.Start, P.End) / P.Speed;
			SpawnFist(P.Start, P.End, P.Birth, Travel, P.Scale, P.Scale, P.Roll, P.bGoldBody, false);
		}
		if (!bFinalFired && Time >= FinalTime)
		{
			FireFinal();
		}
		UpdateHandGlow();
	}

	for (int32 i = 0; i < Fists.Num(); ++i)
	{
		UpdateFist(Fists[i]);
	}

	if (Time >= FinishTime)
	{
		Finish();
	}
}

void AFistBarrageActor::Finish()
{
	if (Phase == EPhase::Done)
	{
		return;
	}
	Phase = EPhase::Done;
	UE_LOG(LogTemp, Log, TEXT("FistBarrage: finished"));
	if (const ACharacter* Ch = Cast<ACharacter>(Caster))
	{
		if (UAnimInstance* Anim = Ch->GetMesh() ? Ch->GetMesh()->GetAnimInstance() : nullptr)
		{
			if (Montage && Anim->Montage_IsPlaying(Montage))
			{
				Anim->Montage_Stop(0.25f, Montage);
			}
		}
	}
	if (Caster) { Caster->SetCanBeDamaged(bSavedCanBeDamaged); }
	SetInputLocked(false);
	ThawCaster();
	Destroy();
}

void AFistBarrageActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// Never leave the caster frozen or invulnerable if we are removed mid-sequence.
	if (Phase == EPhase::Running && Caster)
	{
		Caster->SetCanBeDamaged(bSavedCanBeDamaged);
	}
	SetInputLocked(false);
	ThawCaster();
	Super::EndPlay(EndPlayReason);
}
