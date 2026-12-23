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
	// Spirit-fist palette: the Black Flash scheme (black core, red lightning).
	static const FLinearColor Red(1.00f, 0.06f, 0.05f, 1.f);
	static const FLinearColor HotRed(1.00f, 0.30f, 0.25f, 1.f);

	static float EaseOut(float X) { X = FMath::Clamp(X, 0.f, 1.f); return 1.f - FMath::Cube(1.f - X); }

	/** A real fist is about 14 cm; one spirit-fist "unit" is 60 cm, so fists come out 3-5x bigger. */
	static constexpr float U = 60.f;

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
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereFinder(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> PlaneFinder(TEXT("/Engine/BasicShapes/Plane.Plane"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderFinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> MatFinder(TEXT("/Engine/EngineDebugMaterials/M_SimpleUnlitTranslucent.M_SimpleUnlitTranslucent"));
	CubeMesh = CubeFinder.Object;
	SphereMesh = SphereFinder.Object;
	CylinderMesh = CylinderFinder.Object;
	PlaneMesh = PlaneFinder.Object;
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

void AFistBarrageActor::CollectTargets(TArray<AActor*>& Out) const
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
		if (bEnemy || bProp)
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
	TArray<AActor*> All;
	CollectTargets(All);
	AActor* Best = nullptr;
	float BestScore = TNumericLimits<float>::Max();
	for (AActor* A : All)
	{
		const FVector D = A->GetActorLocation() - Caster->GetActorLocation();
		if (D.Size() > 2500.f) { continue; }
		const float Facing2D = FVector::DotProduct(D.GetSafeNormal2D(), CamForward);
		if (Facing2D < 0.4f) { continue; }
		const float Score = D.Size() / Facing2D;
		if (Score < BestScore) { BestScore = Score; Best = A; }
	}
	return Best;
}

void AFistBarrageActor::ApplyHit(const FVector& Point, float Radius, float Damage)
{
	if (Time - CacheTime > 0.25f)
	{
		CacheTime = Time;
		TArray<AActor*> All;
		CollectTargets(All);
		TargetCache.Reset();
		for (AActor* A : All) { TargetCache.Add(A); }
	}
	AController* CauserController = CasterPC.Get();
	for (const TWeakObjectPtr<AActor>& Weak : TargetCache)
	{
		AActor* A = Weak.Get();
		if (!A || !A->CanBeDamaged())
		{
			continue;
		}
		const FBox Box = A->GetComponentsBoundingBox();
		const float DistSq = Box.IsValid ? Box.ComputeSquaredDistanceToPoint(Point) : FVector::DistSquared(A->GetActorLocation(), Point);
		if (DistSq <= FMath::Square(Radius))
		{
			UGameplayStatics::ApplyDamage(A, Damage, CauserController, Caster, UFistBarrageDamageType::StaticClass());
		}
	}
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

	FistMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/FistBarrage/M_SpiritFist.M_SpiritFist"));
	if (!FistMaterial)
	{
		UE_LOG(LogTemp, Warning, TEXT("FistBarrage: M_SpiritFist not found, using the glow material"));
	}

	RiftMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/FistBarrage/M_SpaceCrack.M_SpaceCrack"));
	TrailMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/FistBarrage/M_SpiritTrail.M_SpiritTrail"));
	GlowMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/FistBarrage/M_SpiritGlow.M_SpiritGlow"));
	FistMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/FistBarrage/SM_SpiritFistMesh.SM_SpiritFistMesh"));
	if (!FistMesh)
	{
		UE_LOG(LogTemp, Warning, TEXT("FistBarrage: SM_SpiritFistMesh not found, using the primitive fist"));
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
					Montage = Anim->PlaySlotAnimationAsDynamicMontage(Seq, FName("DefaultSlot"), 0.15f, 0.4f, FlipRate, 1, -1.f, 0.f);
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
	const float AnimTime = Time * FlipRate;
	if (!Caster || AnimTime > DriveDuration + 0.15f)
	{
		return;
	}
	float Y, Z;
	FB::SampleRoot(FMath::Min(AnimTime, DriveDuration), Y, Z);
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
	const FVector Right = FVector::CrossProduct(FVector::UpVector, Aim);
	const float BaseDepth = FMath::Max(FVector::DotProduct(TargetPoint - Origin, Aim), 300.f);

	// The strip to cover: everything standing near the target, side by side (3 to 5 m wide).
	float MinLat = 0.f, MaxLat = 0.f;
	{
		TArray<AActor*> All;
		CollectTargets(All);
		bool bFirst = true;
		for (AActor* A : All)
		{
			const FVector D = A->GetActorLocation() - Origin;
			if (FMath::Abs(FVector::DotProduct(D, Aim) - BaseDepth) > 700.f) { continue; }
			const float Lat = FVector::DotProduct(D, Right);
			if (FMath::Abs(Lat - FVector::DotProduct(TargetPoint - Origin, Right)) > 450.f) { continue; }
			MinLat = bFirst ? Lat : FMath::Min(MinLat, Lat);
			MaxLat = bFirst ? Lat : FMath::Max(MaxLat, Lat);
			bFirst = false;
		}
		if (bFirst)
		{
			MinLat = MaxLat = FVector::DotProduct(TargetPoint - Origin, Right);
		}
	}
	const float CenterLat = (MinLat + MaxLat) * 0.5f;
	const float HalfWidth = FMath::Clamp((MaxLat - MinLat) * 0.5f + 130.f, 160.f, 250.f);

	FCollisionQueryParams Params(SCENE_QUERY_STAT(FistBarrageGround), false, Caster);
	auto GroundAt = [&](const FVector& P)
	{
		FHitResult Hit;
		return GetWorld()->LineTraceSingleByChannel(Hit, P + FVector(0, 0, 400), P - FVector(0, 0, 1500), ECC_WorldStatic, Params)
			? Hit.ImpactPoint.Z : (Origin.Z - 90.f);
	};

	// ---- Launch net: a regular lattice (equal spacing both ways) in a plane just behind the caster's T-pose.
	// Cells that would touch the body or the outstretched arms are skipped, so the net flows around them.
	constexpr float Cell = 80.f;          // spacing between neighbouring fist origins
	constexpr float PlaneDepth = -45.f;   // behind the arms
	constexpr float ArmZ = 40.f;          // arm height relative to the capsule centre
	constexpr float ArmHalfZ = 22.f, ArmReach = 90.f;
	constexpr float BodyHalfW = 32.f, BodyTop = 85.f, BodyBottom = -90.f;
	constexpr float FistHalf = 32.f;
	TArray<FVector2D> Cells; // (lateral, height)
	for (int32 Row = -1; Row <= 3; ++Row)
	{
		const float Z = ArmZ + Cell * Row;
		for (int32 Col = -4; Col <= 4; ++Col)
		{
			const float L = Cell * Col;
			const bool bBody = FMath::Abs(L) < BodyHalfW + FistHalf && Z + FistHalf > BodyBottom && Z - FistHalf < BodyTop;
			const bool bArms = FMath::Abs(Z - ArmZ) < ArmHalfZ + FistHalf && FMath::Abs(L) < ArmReach + FistHalf;
			if (!bBody && !bArms) { Cells.Add(FVector2D(L, Z)); }
		}
	}
	// One fixed shuffled order, repeated: a cell is only reused after every other cell, so fists alive together never share a spot.
	SlotOrder.Reset();
	for (int32 s = 0; s < Cells.Num(); ++s) { SlotOrder.Add(s); }
	for (int32 s = SlotOrder.Num() - 1; s > 0; --s) { SlotOrder.Swap(s, FMath::RandRange(0, s)); }

	Plan.Reset();
	NextPlan = 0;
	for (int32 i = 0; i < NumFists; ++i)
	{
		FPlan P;
		const float K = static_cast<float>(i) / NumFists;
		P.Birth = BarrageStart + BarrageDuration * FMath::Pow(K, 0.9f);
		P.bAlt = (FMath::RandRange(0, 2) == 0);
		P.Scale = FMath::FRandRange(0.85f, 1.0f);

		const FVector2D& Cell2 = Cells[SlotOrder[i % SlotOrder.Num()]];
		P.Start = Origin + Right * Cell2.X + Aim * PlaneDepth + FVector(0.f, 0.f, Cell2.Y);
		// Each one fires dead straight at a point somewhere in the strip.
		const float Lat = FMath::FRandRange(CenterLat - HalfWidth, CenterLat + HalfWidth);
		const float Depth = BaseDepth + FMath::FRandRange(-110.f, 110.f);
		FVector Pt = Origin + Aim * Depth + Right * Lat;
		Pt.Z = GroundAt(Pt) + FMath::FRandRange(20.f, 170.f);
		P.End = Pt;
		Plan.Add(P);
	}
	UE_LOG(LogTemp, Log, TEXT("FistBarrage: barrage, %d fists, strip %.0f cm wide"), Plan.Num(), HalfWidth * 2.f);
}

// ---------------------------------------------------------------------------------------------
// Spirit fists
// ---------------------------------------------------------------------------------------------

void AFistBarrageActor::SetFistVisible(FFist& F, bool bVisible)
{
	if (F.Root)
	{
		F.Root->SetVisibility(bVisible, true);
	}
}

AFistBarrageActor::FFist* AFistBarrageActor::CreateFist()
{
	using namespace FB;
	Pool.Add(MakeUnique<FFist>());
	FFist& F = *Pool.Last();

	F.Root = NewObject<USceneComponent>(this);
	F.Root->SetMobility(EComponentMobility::Movable);
	F.Root->SetupAttachment(GetRootComponent());
	F.Root->RegisterComponent();

	UMaterialInterface* Solid = FistMaterial ? FistMaterial.Get() : FxMaterial.Get();
	F.MainMat = UMaterialInstanceDynamic::Create(Solid, this);
	F.AccentMat = UMaterialInstanceDynamic::Create(Solid, this);
	F.AuraMat = UMaterialInstanceDynamic::Create(GlowMaterial ? GlowMaterial.Get() : FxMaterial.Get(), this);
	F.TrailMat = UMaterialInstanceDynamic::Create(TrailMaterial ? TrailMaterial.Get() : FxMaterial.Get(), this);
	F.PortalMat = UMaterialInstanceDynamic::Create(RiftMaterial ? RiftMaterial.Get() : FxMaterial.Get(), this);

	auto Add = [&](USceneComponent* Parent, UStaticMesh* Mesh, UMaterialInstanceDynamic* Mat, const FVector& LocU, const FRotator& Rot, const FVector& ScaleU) -> UStaticMeshComponent*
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
		C->SetupAttachment(Parent);
		C->RegisterComponent();
		C->SetRelativeLocationAndRotation(LocU * U, Rot);
		C->SetRelativeScale3D(ScaleU * (U / 100.f)); // engine primitives are 100 units; ScaleU is in fist units
		C->SetMaterial(0, Mat);
		return C;
	};

	if (FistMesh)
	{
		// The real closed-fist model: knuckles point along +X, about 73 x 60 x 60 cm at scale 1.
		Add(F.Root, FistMesh, F.MainMat, FVector::ZeroVector, FRotator::ZeroRotator, FVector(100.f / U));
		if (TrailMaterial && PlaneMesh)
		{
			// A soft, tapering streak made of two crossed planes (not a solid tube): it fades out towards its tail.
			Add(F.Root, PlaneMesh, F.TrailMat, FVector(-1.40f, 0.f, 0.f), FRotator::ZeroRotator, FVector(1.5f, 0.75f, 1.f));
			Add(F.Root, PlaneMesh, F.TrailMat, FVector(-1.40f, 0.f, 0.f), FRotator(0.f, 0.f, 90.f), FVector(1.5f, 0.75f, 1.f));
		}
		else
		{
			Add(F.Root, CylinderMesh, F.TrailMat, FVector(-1.25f, 0.f, 0.f), FRotator(90.f, 0.f, 0.f), FVector(0.45f, 0.45f, 1.2f)); // spirit forearm, constant size
		}
	}
	else
	{
		// Fallback: an armoured fist built from primitives.
		Add(F.Root, CubeMesh, F.MainMat, FVector(-0.05f, 0.f, 0.f), FRotator::ZeroRotator, FVector(0.85f, 1.05f, 0.60f));
		Add(F.Root, CylinderMesh, F.MainMat, FVector(-0.80f, 0.f, 0.f), FRotator(90.f, 0.f, 0.f), FVector(0.55f, 0.55f, 0.90f));
		for (int32 i = 0; i < 4; ++i)
		{
			const float Y = -0.375f + 0.25f * i;
			Add(F.Root, SphereMesh, F.AccentMat, FVector(0.42f, Y, 0.20f), FRotator::ZeroRotator, FVector(0.36f));
			Add(F.Root, CylinderMesh, F.MainMat, FVector(0.55f, Y, -0.02f), FRotator::ZeroRotator, FVector(0.24f, 0.24f, 0.52f));
		}
		Add(F.Root, CylinderMesh, F.AccentMat, FVector(0.64f, 0.f, -0.24f), FRotator(0.f, 0.f, 90.f), FVector(0.22f, 0.22f, 1.00f));
		Add(F.Root, CylinderMesh, F.TrailMat, FVector(-2.35f, 0.f, 0.f), FRotator(90.f, 0.f, 0.f), FVector(0.40f, 0.40f, 2.60f));
	}
	F.Aura = Add(GetRootComponent(), SphereMesh, F.AuraMat, FVector::ZeroVector, FRotator::ZeroRotator, FVector(1.9f));
	F.Portal = Add(GetRootComponent(), PlaneMesh ? PlaneMesh.Get() : CylinderMesh.Get(), F.PortalMat, FVector::ZeroVector, FRotator::ZeroRotator, FVector(1.7f, 1.7f, 1.f));

	SetFistVisible(F, false);
	F.Aura->SetVisibility(false);
	F.Portal->SetVisibility(false);
	return &F;
}

AFistBarrageActor::FFist* AFistBarrageActor::ActivateFist(const FPlan& P)
{
	using namespace FB;
	FFist* F = nullptr;
	for (TUniquePtr<FFist>& Candidate : Pool)
	{
		if (!Candidate->bActive) { F = Candidate.Get(); break; }
	}
	if (!F && Pool.Num() < PoolSize)
	{
		F = CreateFist();
	}
	if (!F)
	{
		return nullptr;
	}
	F->bActive = true;
	F->bImpacted = false;
	F->RiftSeed = FMath::FRandRange(0.f, 50.f);
	F->RiftRoll = FMath::FRandRange(0.f, 360.f);
	F->Start = P.Start;
	F->End = P.End;
	F->Birth = P.Birth;
	F->Scale = P.Scale;
	F->Travel = FMath::Max(FVector::Dist(P.Start, P.End) / FistSpeed, 0.05f);

	// Black armour with red light, some of them dark crimson.
	const FLinearColor Base = P.bAlt ? FLinearColor(0.045f, 0.f, 0.002f) : FLinearColor(0.004f, 0.002f, 0.002f);
	const FLinearColor Glow = P.bAlt ? FLinearColor(Red.R * 0.6f, 0.f, 0.02f) : FLinearColor(Red.R * 0.45f, Red.G * 0.45f, Red.B * 0.45f);
	F->MainMat->SetVectorParameterValue(TEXT("Base"), Base);
	F->MainMat->SetVectorParameterValue(TEXT("Glow"), Glow);
	F->MainMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(Base.R * 4.f, Base.G * 4.f, Base.B * 4.f, 1.f)); // fallback material
	const FLinearColor AccentGlow(HotRed.R * 1.6f, HotRed.G * 1.6f, HotRed.B * 1.6f);
	F->AccentMat->SetVectorParameterValue(TEXT("Base"), FLinearColor(0.02f, 0.f, 0.f));
	F->AccentMat->SetVectorParameterValue(TEXT("Glow"), AccentGlow);
	F->AccentMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(Red.R * 8.f, Red.G * 8.f, Red.B * 8.f, 1.f));
	F->TrailMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(HotRed.R * 1.3f, HotRed.G * 1.3f, HotRed.B * 1.3f, TrailMaterial ? 0.85f : 0.28f));
	return F;
}

void AFistBarrageActor::Impact(FFist& F)
{
	F.bImpacted = true;
	F.ImpactTime = Time;
	ApplyHit(F.End, 140.f, MeleeDamage * 0.15f);
	SetFistVisible(F, false);
	F.Portal->SetVisibility(false);
}

void AFistBarrageActor::UpdateFist(FFist& F)
{
	using namespace FB;
	const float T = Time - F.Birth;
	if (T < 0.f)
	{
		return;
	}
	const float S = F.Scale;

	if (F.bImpacted)
	{
		// Burst where the fist landed.
		const float K = (Time - F.ImpactTime) / 0.22f;
		if (K >= 1.f)
		{
			F.Aura->SetVisibility(false);
			F.bActive = false;
			return;
		}
		F.Aura->SetVisibility(true);
		F.Aura->SetWorldLocation(F.End);
		F.Aura->SetWorldScale3D(FVector((0.9f + 2.4f * EaseOut(K)) * (U / 100.f) * S));
		F.AuraMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(HotRed.R * 3.f, HotRed.G * 3.f, HotRed.B * 3.f, (GlowMaterial ? 0.9f : 0.5f) * (1.f - K)));
		return;
	}

	const FVector Dir = (F.End - F.Start).GetSafeNormal();
	const FQuat Rot = FRotationMatrix::MakeFromX(Dir).ToQuat();
	const float FlightT = T - HoverTime;
	const FVector Pos = FlightT <= 0.f ? F.Start : FMath::Lerp(F.Start, F.End, FMath::Clamp(FlightT / F.Travel, 0.f, 1.f));

	// The fist appears just after the ripple opens.
	if (T >= 0.06f && !F.Root->IsVisible())
	{
		SetFistVisible(F, true);
		F.Aura->SetVisibility(true);
	}
	F.Root->SetWorldLocationAndRotation(Pos, Rot);
	F.Root->SetWorldScale3D(FVector(S));
	F.Aura->SetWorldLocation(Pos);
	F.Aura->SetWorldScale3D(FVector(1.9f * (U / 100.f) * S));
	F.AuraMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(Red.R * 1.6f, Red.G * 1.6f, Red.B * 1.6f, FlightT > 0.f ? (GlowMaterial ? 0.30f : 0.12f) : (GlowMaterial ? 0.22f : 0.08f)));

	// Ripple left at the spawn point: opens, holds while the fist hovers, closes when it fires.
	const float PortalAlpha = FMath::Clamp(0.55f * (T < HoverTime ? 1.f : 1.f - (T - HoverTime) / 0.2f), 0.f, 0.55f);
	if (PortalAlpha > 0.01f)
	{
		const float D = 1.7f * (U / 100.f) * S * (0.55f + 0.45f * EaseOut(T / 0.18f));
		F.Portal->SetVisibility(true);
		const FQuat RiftQuat = FRotationMatrix::MakeFromZ(Dir).ToQuat() * FQuat(FVector::ZAxisVector, FMath::DegreesToRadians(F.RiftRoll));
		F.Portal->SetWorldLocationAndRotation(F.Start - Dir * (0.95f * U * S), RiftQuat);
		F.Portal->SetWorldScale3D(FVector(D, D, 1.f));
		F.PortalMat->SetScalarParameterValue(TEXT("Seed"), F.RiftSeed);
		F.PortalMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(HotRed.R * 1.8f, HotRed.G * 1.8f, HotRed.B * 1.8f, PortalAlpha / 0.55f));
	}
	else
	{
		F.Portal->SetVisibility(false);
	}

	if (FlightT >= F.Travel)
	{
		Impact(F);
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

	// Build the pool of fists during the flip so nothing has to be created mid-barrage.
	for (int32 i = 0; i < 3 && Pool.Num() < PoolSize && Time < BarrageStart; ++i)
	{
		CreateFist();
	}

	if (!bBarrageStarted && Time >= BarrageStart)
	{
		StartBarrage();
	}
	if (bBarrageStarted)
	{
		while (NextPlan < Plan.Num() && Time >= Plan[NextPlan].Birth)
		{
			ActivateFist(Plan[NextPlan++]);
		}
		for (TUniquePtr<FFist>& F : Pool)
		{
			if (F->bActive)
			{
				UpdateFist(*F);
			}
		}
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
