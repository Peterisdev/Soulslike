#include "FistBarrageActor.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Components/PostProcessComponent.h"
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

	// A gentle dark-red grade over the whole skill (the Black Flash has its own, stronger one).
	Grade = CreateDefaultSubobject<UPostProcessComponent>(TEXT("Grade"));
	Grade->SetupAttachment(Root);
	Grade->bUnbound = true;
	Grade->Priority = 80.f;
	Grade->BlendWeight = 0.f;
	FPostProcessSettings& GS = Grade->Settings;
	GS.bOverride_ColorGain = true;
	GS.bOverride_ColorSaturation = true;
	GS.bOverride_VignetteIntensity = true;
	GS.ColorGain = FVector4(0.78f, 0.50f, 0.50f, 1.f);
	GS.ColorSaturation = FVector4(0.75f, 0.50f, 0.50f, 1.f);
	GS.VignetteIntensity = 1.3f;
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

	// Glows that gather in the hands while the skill charges.
	for (int32 i = 0; i < 2; ++i)
	{
		UStaticMeshComponent* O = NewObject<UStaticMeshComponent>(this);
		O->SetStaticMesh(SphereMesh);
		O->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		O->SetCastShadow(false);
		O->bAffectDynamicIndirectLighting = false;
		O->SetMobility(EComponentMobility::Movable);
		O->SetupAttachment(GetRootComponent());
		O->RegisterComponent();
		ChargeMat[i] = UMaterialInstanceDynamic::Create(GlowMaterial ? GlowMaterial.Get() : FxMaterial.Get(), this);
		O->SetMaterial(0, ChargeMat[i]);
		O->SetVisibility(false);
		ChargeOrb[i] = O;
	}
	DebrisMat = UMaterialInstanceDynamic::Create(FxMaterial, this);
	DebrisMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.03f, 0.f, 0.005f, 1.f));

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
	constexpr float Cell = 102.f;         // spacing between neighbouring fist origins
	constexpr float PlaneDepth = 70.f;    // a little ahead of the caster, clear of the arms and away from the camera
	constexpr float ArmZ = 40.f;          // arm height relative to the capsule centre
	constexpr float ArmHalfZ = 22.f, ArmReach = 90.f;
	constexpr float BodyHalfW = 32.f, BodyTop = 85.f, BodyBottom = -90.f;
	constexpr float FistHalf = 32.f;
	TArray<FVector2D> Cells; // (lateral, height)
	for (int32 Row = -1; Row <= 3; ++Row)
	{
		const float Z = ArmZ + Cell * Row;
		for (int32 Col = -3; Col <= 3; ++Col)
		{
			const float L = Cell * Col;
			const bool bBody = FMath::Abs(L) < BodyHalfW + FistHalf && Z + FistHalf > BodyBottom && Z - FistHalf < BodyTop;
			const bool bArms = FMath::Abs(Z - ArmZ) < ArmHalfZ + FistHalf && FMath::Abs(L) < ArmReach + FistHalf;
			if (!bBody && !bArms) { Cells.Add(FVector2D(L, Z)); }
		}
	}
	// Waves ripple outwards: every cell of the lattice fires once per wave, the middle ones first and the edges last.
	const FVector2D Centre(0.f, ArmZ + Cell);
	float MaxD = 1.f;
	for (const FVector2D& C2 : Cells) { MaxD = FMath::Max(MaxD, (C2 - Centre).Size()); }
	const float MaxLatCell = Cell * 3.f;

	Plan.Reset();
	NextPlan = 0;
	for (int32 W = 0; W < NumWaves; ++W)
	{
		for (const FVector2D& Cell2 : Cells)
		{
			FPlan P;
			const float R = (Cell2 - Centre).Size() / MaxD; // 0 in the middle, 1 at the edge
			P.Birth = BarrageStart + W * WaveGap + R * RollSpan + FMath::FRandRange(0.f, 0.03f);
			// Left of the caster: left-handed fist (the asset as it is). Right: right-handed (the asset flipped). The centre column alternates.
			P.Side = Cell2.X < -1.f ? -1.f : (Cell2.X > 1.f ? 1.f : (FMath::RandBool() ? 1.f : -1.f));
			P.bAlt = (FMath::RandRange(0, 2) == 0);
			P.bHeavy = (R > 0.3f && FMath::FRand() < 0.14f);
			P.Scale = P.bHeavy ? FMath::FRandRange(1.45f, 1.7f) : FMath::FRandRange(0.85f, 1.0f);
			P.Speed = P.bHeavy ? 0.75f : FMath::FRandRange(0.95f, 1.35f);
			P.Hover = P.bHeavy ? 0.5f : HoverTime;
			P.Start = Origin + Right * Cell2.X + Aim * PlaneDepth + FVector(0.f, 0.f, Cell2.Y);
			// Each one fires dead straight at the strip; the side it hits follows the side it came from, so the impacts roll outwards too.
			// Nearly parallel flight: a fist lands about where it started sideways, so the net falls like an area attack instead of converging.
			const float Lat = CenterLat + Cell2.X * 0.92f + FMath::FRandRange(-0.12f, 0.12f) * HalfWidth;
			const float Depth = BaseDepth + FMath::FRandRange(-110.f, 110.f);
			FVector Pt = Origin + Aim * Depth + Right * Lat;
			P.GroundZ = GroundAt(Pt);
			Pt.Z = P.GroundZ + FMath::FRandRange(20.f, 170.f);
			P.End = Pt;
			Plan.Add(P);
		}
	}
	// The closing blow: two huge fists, one from each side, that slam together on the middle of the strip.
	FinisherPoint = Origin + Aim * BaseDepth + Right * CenterLat;
	for (const float Side : { -1.f, 1.f })
	{
		FPlan P;
		P.Birth = FinisherBirth;
		P.bFinisher = true;
		P.Scale = 2.5f;
		P.Speed = 0.85f;
		P.Hover = FinisherHover;
		P.Side = Side;
		P.Start = Origin + Right * (Side * 215.f) + Aim * 70.f + FVector(0.f, 0.f, 105.f);
		// Landing spots mirror each other about the caster's aim axis, so the two fists are exact mirror images.
		FVector Pt = Origin + Aim * BaseDepth - Right * (Side * 150.f);
		P.GroundZ = GroundAt(Origin + Aim * BaseDepth);
		Pt.Z = P.GroundZ + 80.f;
		P.End = Pt;
		Plan.Add(P);
	}	Plan.Sort([](const FPlan& A, const FPlan& B) { return A.Birth < B.Birth; });	UE_LOG(LogTemp, Log, TEXT("FistBarrage: barrage, %d fists in %d waves, strip %.0f cm wide"), Plan.Num(), NumWaves, HalfWidth * 2.f);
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
	// Only the primitive-built fallback fist uses the accent material; an unreferenced MID would be garbage collected.
	F.AccentMat = FistMesh ? nullptr : UMaterialInstanceDynamic::Create(Solid, this);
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
	F.Portal = Add(GetRootComponent(), PlaneMesh ? PlaneMesh.Get() : CylinderMesh.Get(), F.PortalMat, FVector::ZeroVector, FRotator::ZeroRotator, FVector(1.3f, 1.3f, 1.f));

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
	if (P.bFinisher)
	{
		F->RiftSeed = 17.f;  // same crack pattern on both sides, mirrored
		F->RiftRoll = 0.f;
	}
	F->Start = P.Start;
	F->End = P.End;
	F->Birth = P.Birth;
	F->Scale = P.Scale;
	F->Hover = P.Hover;
	F->GroundZ = P.GroundZ;
	F->bHeavy = P.bHeavy;
	F->bFinisher = P.bFinisher;
	F->Side = P.Side;
	F->bLaunched = false;
	if (P.bFinisher && !F->Portal2 && RiftMaterial && PlaneMesh)
	{
		// The finishers get a second, denser layer of cracks over the first.
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
		C->SetStaticMesh(PlaneMesh);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCastShadow(false);
		C->SetReceivesDecals(false);
		C->bAffectDynamicIndirectLighting = false;
		C->SetMobility(EComponentMobility::Movable);
		C->SetupAttachment(GetRootComponent());
		C->RegisterComponent();
		F->Portal2Mat = UMaterialInstanceDynamic::Create(RiftMaterial, this);
		C->SetMaterial(0, F->Portal2Mat);
		C->SetVisibility(false);
		F->Portal2 = C;
	}
	F->Travel = FMath::Max(FVector::Dist(P.Start, P.End) / (FistSpeed * P.Speed), 0.05f);

	// Black armour with red light, some of them dark crimson.
	const FLinearColor Base = P.bAlt ? FLinearColor(0.045f, 0.f, 0.002f) : FLinearColor(0.004f, 0.002f, 0.002f);
	const FLinearColor Glow = P.bAlt ? FLinearColor(Red.R * 0.6f, 0.f, 0.02f) : FLinearColor(Red.R * 0.45f, Red.G * 0.45f, Red.B * 0.45f);
	F->MainMat->SetVectorParameterValue(TEXT("Base"), Base);
	F->MainMat->SetVectorParameterValue(TEXT("Glow"), Glow);
	F->MainMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(Base.R * 4.f, Base.G * 4.f, Base.B * 4.f, 1.f)); // fallback material
	const FLinearColor AccentGlow(HotRed.R * 1.6f, HotRed.G * 1.6f, HotRed.B * 1.6f);
	if (F->AccentMat)
	{
		F->AccentMat->SetVectorParameterValue(TEXT("Base"), FLinearColor(0.02f, 0.f, 0.f));
		F->AccentMat->SetVectorParameterValue(TEXT("Glow"), AccentGlow);
		F->AccentMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(Red.R * 8.f, Red.G * 8.f, Red.B * 8.f, 1.f));
	}
	F->TrailMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(HotRed.R * 1.3f, HotRed.G * 1.3f, HotRed.B * 1.3f, TrailMaterial ? 0.85f : 0.28f));
	return F;
}

void AFistBarrageActor::Impact(FFist& F)
{
	F.bImpacted = true;
	F.ImpactTime = Time;
	SetFistVisible(F, false);
	F.Portal->SetVisibility(false);
	if (F.Portal2) { F.Portal2->SetVisibility(false); }

	const FVector Ground(F.End.X, F.End.Y, F.GroundZ);
	if (F.bFinisher)
	{
		ApplyHit(F.End, 330.f, MeleeDamage * 1.2f);
		AddCrack(Ground, 520.f);
		AddDebris(Ground + FVector(0, 0, 30.f), 24, 1300.f, 24.f);
		FinisherShake = FMath::Max(FinisherShake, 2.6f);
		if (!bFinisherLanded)
		{
			// Both fists land together: one big Black Flash where they meet.
			bFinisherLanded = true;
			FinisherLandTime = Time;
			AddCrack(FVector(FinisherPoint.X, FinisherPoint.Y, F.GroundZ), 760.f);
			FBlackFlashStyle Big;
			Big.Scale = 1.7f;
			Big.BoltScale = 0.6f;
			Big.HitStop = 0.16f;
			Big.Duration = 1.0f;
			SpawnFlash(FinisherPoint + FVector(0.f, 0.f, 20.f), Aim, Big);
		}
		return;
	}	ApplyHit(F.End, F.bHeavy ? 220.f : 140.f, MeleeDamage * (F.bHeavy ? 0.4f : 0.15f));
	AddCrack(Ground, (F.bHeavy ? 3.4f : 2.5f) * FB::U * F.Scale * 0.6f * 2.f);
	if (F.bHeavy || (++WhooshCounter % 3) == 0)
	{
		AddDebris(Ground + FVector(0, 0, 15.f), F.bHeavy ? 9 : 4, F.bHeavy ? 650.f : 420.f, F.bHeavy ? 14.f : 8.f);
	}
	ShakeEnergy = FMath::Min(ShakeEnergy + (F.bHeavy ? 0.22f : 0.05f), 1.2f);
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
	// How the fist is turned: it travels from its origin to its target, but it is oriented like a punch thrown along the aim
	// (mostly level, only slightly pitched, yaw mostly the aim) so the origin angles stay consistent across the whole net.
	FVector Face;
	{
		const FRotator DirRot = Dir.Rotation();
		const float AimYaw = Aim.Rotation().Yaw;
		FRotator FaceRot;
		FaceRot.Pitch = FMath::Clamp(DirRot.Pitch, -9.f, 4.f);
		FaceRot.Yaw = AimYaw + FMath::FindDeltaAngleDegrees(AimYaw, DirRot.Yaw) * 0.3f;
		if (F.bFinisher)
		{
			// Exactly mirrored: level, each turned the same few degrees inwards.
			FaceRot.Pitch = -3.f;
			FaceRot.Yaw = AimYaw - F.Side * 5.f;
		}
		FaceRot.Roll = 0.f;
		Face = FaceRot.Vector();
	}
	const FQuat Rot = FRotationMatrix::MakeFromX(Face).ToQuat();
	const float FlightT = T - F.Hover;
	const FVector Pos = FlightT <= 0.f ? F.Start : FMath::Lerp(F.Start, F.End, FMath::Clamp(FlightT / F.Travel, 0.f, 1.f));

	// The fist appears just after the ripple opens.
	if (T >= 0.06f && !F.Root->IsVisible())
	{
		SetFistVisible(F, true);
		F.Aura->SetVisibility(true);
	}
	// A fist right in front of the lens would show the inside of its open wrist: shrink it away as it gets close.
	float NearK = 1.f;
	if (const APlayerController* CamPC = CasterPC.Get())
	{
		if (CamPC->PlayerCameraManager)
		{
			NearK = FMath::SmoothStep(70.f, 230.f, static_cast<float>(FVector::Dist(Pos, CamPC->PlayerCameraManager->GetCameraLocation())));
		}
	}
	F.Root->SetWorldLocationAndRotation(Pos, Rot);
	const float FistS = FMath::Max(S * NearK, 0.001f);
	F.Root->SetWorldScale3D(F.Side > 0.f ? FVector(FistS, -FistS, FistS) : FVector(FistS)); // the right finisher is a mirror of the left
	F.Aura->SetWorldLocation(Pos);
	F.Aura->SetWorldScale3D(FVector(1.9f * (U / 100.f) * S));
	F.AuraMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(Red.R * 1.6f, Red.G * 1.6f, Red.B * 1.6f, FlightT > 0.f ? (GlowMaterial ? 0.30f : 0.12f) : (GlowMaterial ? 0.22f : 0.08f)));

	// Sonic boom when a huge fist is let go: a flat shockwave ring (Black Flash style) with a quick impact-frame flash.
	if (F.bFinisher && !F.bLaunched && FlightT >= 0.f)
	{
		F.bLaunched = true;
		FBlackFlashStyle Boom;
		Boom.Scale = 1.7f;
		Boom.HitStop = 0.f;
		Boom.bBurst = true;
		Boom.bRingOnly = true;
		Boom.BoltScale = 0.f;
		Boom.bImpactFrames = !bLaunchFrames; // one flash for the pair, a ring for each fist
		Boom.FrameScale = 0.4f;
		Boom.bGrade = false;
		Boom.RingLife = 0.62f;
		Boom.Duration = 0.8f;
		bLaunchFrames = true;
		SpawnFlash(F.Start, Dir, Boom);
	}

	// The huge fists crackle with black lightning while they hang there.
	if (F.bFinisher && T > 0.25f && T < F.Hover - 0.15f && Time >= F.NextCrackle)
	{
		F.NextCrackle = Time + 0.11f;
		FBlackFlashStyle Crackle;
		Crackle.Scale = 0.5f;
		Crackle.HitStop = 0.f;
		Crackle.bImpactFrames = false;
		Crackle.bGrade = false;
		Crackle.bBurst = false;
		Crackle.BoltScale = 0.3f;
		Crackle.Duration = 0.3f;
		SpawnFlash(F.Start, Dir, Crackle);
	}

	// Ripple left at the spawn point: opens, holds while the fist hovers, closes when it fires.
	const float PortalMax = F.bFinisher ? 1.0f : 0.55f; // the finishers' portals are much brighter
	const float PortalAlpha = FMath::Clamp(PortalMax * (T < F.Hover ? 1.f : 1.f - (T - F.Hover) / 0.2f), 0.f, PortalMax);
	if (PortalAlpha > 0.01f)
	{
		const float D = (F.bFinisher ? 2.1f : 1.3f) * (U / 100.f) * S * (0.55f + 0.45f * EaseOut(T / 0.18f));
		F.Portal->SetVisibility(true);
		const FQuat RiftQuat = FRotationMatrix::MakeFromZ(Face).ToQuat() * FQuat(FVector::ZAxisVector, FMath::DegreesToRadians(F.RiftRoll));
		F.Portal->SetWorldLocationAndRotation(F.Start - Face * (0.95f * U * S), RiftQuat);
		const float Flip = F.Side > 0.f ? -1.f : 1.f;
		F.Portal->SetWorldScale3D(FVector(D, D * Flip, 1.f));
		F.PortalMat->SetScalarParameterValue(TEXT("Seed"), F.RiftSeed);
		const float Bright = F.bFinisher ? 3.4f : 1.8f;
		F.PortalMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(HotRed.R * Bright, HotRed.G * Bright, HotRed.B * Bright, PortalAlpha / PortalMax));
		if (F.Portal2)
		{
			// Inner layer: smaller, turned, different crack pattern, white-hot.
			F.Portal2->SetVisibility(true);
			F.Portal2->SetWorldLocationAndRotation(F.Start - Face * (0.93f * U * S), RiftQuat * FQuat(FVector::ZAxisVector, FMath::DegreesToRadians(38.f * Flip)));
			F.Portal2->SetWorldScale3D(FVector(D * 0.66f, D * 0.66f * Flip, 1.f));
			F.Portal2Mat->SetScalarParameterValue(TEXT("Seed"), F.RiftSeed + 23.7f);
			F.Portal2Mat->SetVectorParameterValue(TEXT("Color"), FLinearColor(3.0f, 2.2f, 2.0f, PortalAlpha));
		}
	}
	else
	{
		F.Portal->SetVisibility(false);
		if (F.Portal2) { F.Portal2->SetVisibility(false); }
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
	const float Dt = FMath::Min(DeltaSeconds, 0.1f);
	Time += Dt;

	DriveCaster();
	UpdateCharge();

	// The moment the T-pose is complete: a short freeze and a flash of black lightning, like the landing of a heavy technique.
	if (!bSnapDone && Time >= BarrageStart - 0.02f)
	{
		bSnapDone = true;
		FBlackFlashStyle Snap;
		Snap.Scale = 1.1f;
		Snap.HitStop = 0.09f;
		Snap.bImpactFrames = false;
		Snap.BoltScale = 0.8f;
		Snap.Duration = 0.7f;
		SpawnFlash(Caster->GetActorLocation() + FVector(0.f, 0.f, 20.f) + Aim * 80.f, Aim, Snap);
	}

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

	UpdateExtras(Dt);
	DriveCamera(Dt);

	if (Time >= FinishTime)
	{
		Finish();
	}
}

// ---------------------------------------------------------------------------------------------
// Finishing touches: charge-up, ground cracks, debris, camera, sound
// ---------------------------------------------------------------------------------------------

void AFistBarrageActor::SpawnFlash(const FVector& At, const FVector& Dir, const FBlackFlashStyle& Style)
{
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (ABlackFlashActor* Fx = GetWorld()->SpawnActor<ABlackFlashActor>(ABlackFlashActor::StaticClass(), FTransform::Identity, Params))
	{
		Fx->Begin(At, Dir, Style);
	}
}

void AFistBarrageActor::UpdateCharge()
{
	using namespace FB;
	constexpr float ChargeStart = 0.8f;
	const float ChargeEnd = BarrageStart + 0.12f;
	const bool bOn = Time >= ChargeStart && Time < ChargeEnd;
	const ACharacter* Ch = Cast<ACharacter>(Caster);
	USkeletalMeshComponent* Mesh = Ch ? Ch->GetMesh() : nullptr;
	for (int32 i = 0; i < 2; ++i)
	{
		if (!ChargeOrb[i])
		{
			continue;
		}
		if (!bOn || !Mesh)
		{
			ChargeOrb[i]->SetVisibility(false);
			continue;
		}
		const float K = (Time - ChargeStart) / (ChargeEnd - ChargeStart);
		const float Pulse = 1.f + 0.22f * FMath::Sin(Time * 42.f + i * 2.f);
		const float Size = (0.25f + 0.85f * EaseOut(K)) * (U / 100.f) * 1.1f * Pulse;
		ChargeOrb[i]->SetVisibility(true);
		ChargeOrb[i]->SetWorldLocation(Mesh->GetSocketLocation(i == 0 ? FName(TEXT("hand_l")) : FName(TEXT("hand_r"))));
		ChargeOrb[i]->SetWorldScale3D(FVector(Size));
		ChargeMat[i]->SetVectorParameterValue(TEXT("Color"), FLinearColor(Red.R * 2.4f, Red.G * 2.4f, Red.B * 2.4f, 0.28f + 0.35f * K));
	}
	// Black lightning crawling off the hands.
	if (bOn && Mesh && Time >= 0.95f && Time >= NextChargeBolt)
	{
		NextChargeBolt = Time + 0.1f;
		ChargeSide ^= 1;
		const FVector Hand = Mesh->GetSocketLocation(ChargeSide == 0 ? FName(TEXT("hand_l")) : FName(TEXT("hand_r")));
		const FVector Out = (Hand - Caster->GetActorLocation()).GetSafeNormal();
		FBlackFlashStyle Crackle;
		Crackle.Scale = 0.35f + 0.45f * (Time - 0.95f) / FMath::Max(ChargeEnd - 0.95f, 0.01f);
		Crackle.HitStop = 0.f;
		Crackle.bImpactFrames = false;
		Crackle.bGrade = false;
		Crackle.bBurst = false;
		Crackle.BoltScale = 0.22f;
		Crackle.Duration = 0.3f;
		SpawnFlash(Hand, Out, Crackle);
	}
}

void AFistBarrageActor::AddCrack(const FVector& OnGround, float Size)
{
	if (!RiftMaterial || !PlaneMesh || Cracks.Num() >= 170)
	{
		return;
	}
	Cracks.Add(MakeUnique<FCrack>());
	FCrack& K = *Cracks.Last();
	UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
	C->SetStaticMesh(PlaneMesh);
	C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	C->SetCastShadow(false);
	C->SetReceivesDecals(false);
	C->bAffectDynamicIndirectLighting = false;
	C->SetMobility(EComponentMobility::Movable);
	C->SetupAttachment(GetRootComponent());
	C->RegisterComponent();
	K.MID = UMaterialInstanceDynamic::Create(RiftMaterial, this);
	K.MID->SetScalarParameterValue(TEXT("Seed"), FMath::FRandRange(0.f, 50.f));
	K.MID->SetVectorParameterValue(TEXT("Color"), FLinearColor(FB::HotRed.R * 1.5f, FB::HotRed.G * 1.5f, FB::HotRed.B * 1.5f, 0.f));
	C->SetMaterial(0, K.MID);
	C->SetWorldLocationAndRotation(OnGround + FVector(0.f, 0.f, 2.f), FRotator(0.f, FMath::FRandRange(0.f, 360.f), 0.f));
	C->SetWorldScale3D(FVector(Size / 100.f, Size / 100.f, 1.f));
	K.Comp = C;
	K.Birth = Time;
	K.Scale = Size;
}

void AFistBarrageActor::AddDebris(const FVector& At, int32 Count, float Power, float Size)
{
	constexpr int32 MaxDebris = 170;
	if (!CubeMesh || !DebrisMat)
	{
		return;
	}
	for (int32 i = 0; i < Count; ++i)
	{
		const int32 Slot = (NextDebris++) % MaxDebris;
		if (DebrisPool.Num() <= Slot)
		{
			DebrisPool.AddDefaulted();
			UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
			C->SetStaticMesh(CubeMesh);
			C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			C->SetCastShadow(false);
			C->SetReceivesDecals(false);
			C->bAffectDynamicIndirectLighting = false;
			C->SetMobility(EComponentMobility::Movable);
			C->SetupAttachment(GetRootComponent());
			C->RegisterComponent();
			C->SetMaterial(0, DebrisMat);
			DebrisPool.Last().Comp = C;
		}
		FDebris& D = DebrisPool[Slot];
		const FVector Dir = (FVector(FMath::FRandRange(-1.f, 1.f), FMath::FRandRange(-1.f, 1.f), FMath::FRandRange(0.5f, 1.6f))).GetSafeNormal();
		D.Vel = Dir * Power * FMath::FRandRange(0.5f, 1.f);
		D.Spin = FVector(FMath::FRandRange(-400.f, 400.f), FMath::FRandRange(-400.f, 400.f), FMath::FRandRange(-400.f, 400.f));
		D.Birth = Time;
		D.Life = FMath::FRandRange(0.5f, 0.95f);
		D.Size = Size * FMath::FRandRange(0.5f, 1.2f);
		D.Comp->SetVisibility(true);
		D.Comp->SetWorldLocationAndRotation(At, FRotator(FMath::FRandRange(0.f, 360.f), FMath::FRandRange(0.f, 360.f), 0.f));
		D.Comp->SetWorldScale3D(FVector(D.Size / 100.f, D.Size / 100.f * FMath::FRandRange(0.6f, 1.f), D.Size / 100.f * FMath::FRandRange(0.4f, 0.9f)));
	}
}

void AFistBarrageActor::UpdateExtras(float Dt)
{
	const float FadeOut = FMath::Clamp((FinishTime - Time) / 1.0f, 0.f, 1.f);
	for (TUniquePtr<FCrack>& K : Cracks)
	{
		const float Age = Time - K->Birth;
		if (Age < 0.2f || FadeOut < 1.f)
		{
			const float A = FMath::Clamp(Age / 0.08f, 0.f, 1.f) * FadeOut;
			K->MID->SetVectorParameterValue(TEXT("Color"), FLinearColor(FB::HotRed.R * 1.5f, FB::HotRed.G * 1.5f, FB::HotRed.B * 1.5f, A));
		}
	}
	for (FDebris& D : DebrisPool)
	{
		const float Age = Time - D.Birth;
		if (!D.Comp || !D.Comp->IsVisible())
		{
			continue;
		}
		if (Age >= D.Life)
		{
			D.Comp->SetVisibility(false);
			continue;
		}
		D.Vel.Z -= 1500.f * Dt;
		D.Comp->AddWorldOffset(D.Vel * Dt);
		D.Comp->AddLocalRotation(FRotator(D.Spin.X * Dt, D.Spin.Y * Dt, D.Spin.Z * Dt));
		const float Shrink = 1.f - FMath::Clamp((Age / D.Life - 0.6f) / 0.4f, 0.f, 1.f);
		const float S = D.Size / 100.f * Shrink;
		D.Comp->SetWorldScale3D(FVector(S, S * 0.8f, S * 0.6f));
	}
}

void AFistBarrageActor::DriveCamera(float Dt)
{
	// Screen: a gentle dark-red grade that builds with the charge and clears after the final blow.
	if (Grade)
	{
		Grade->BlendWeight = FMath::Clamp((Time - 0.7f) / 0.8f, 0.f, 1.f) * FMath::Clamp((FinishTime - Time) / 1.0f, 0.f, 1.f) * 0.65f;
	}
	// Shake: a constant tremor under the barrage, a kick on every heavy landing and a big one for the final blow.
	ShakeEnergy = FMath::Max(0.f, ShakeEnergy - 3.f * Dt);
	FinisherShake = FMath::Max(0.f, FinisherShake - 2.4f * Dt);
	const float Base = (bBarrageStarted && Time < FinishTime - 0.6f) ? 0.1f : 0.f;
	const float Mag = Base + ShakeEnergy + FinisherShake;
	const FRotator Shake(
		(FMath::Sin(Time * 53.f) * 0.6f + FMath::Sin(Time * 97.f + 1.f) * 0.4f) * Mag,
		(FMath::Sin(Time * 61.f + 2.f) * 0.6f + FMath::Sin(Time * 89.f) * 0.4f) * Mag,
		0.f);
	if (APlayerController* PC = CasterPC.Get())
	{
		PC->SetControlRotation(PC->GetControlRotation() - AppliedShake + Shake);
		AppliedShake = Shake;
	}
}

void AFistBarrageActor::RestoreCamera()
{
	if (Grade)
	{
		Grade->BlendWeight = 0.f;
	}
	if (APlayerController* PC = CasterPC.Get())
	{
		PC->SetControlRotation(PC->GetControlRotation() - AppliedShake);
	}
	AppliedShake = FRotator::ZeroRotator;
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
	RestoreCamera();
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
	RestoreCamera();
	SetInputLocked(false);
	ThawCaster();
	Super::EndPlay(EndPlayReason);
}
