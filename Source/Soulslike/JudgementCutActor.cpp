#include "JudgementCutActor.h"

#include "Components/PostProcessComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/DamageType.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "UObject/ConstructorHelpers.h"

namespace JC
{
	static const FLinearColor Blue(0.20f, 0.55f, 1.00f, 1.f);
	static const FLinearColor Cyan(0.45f, 0.85f, 1.00f, 1.f);
	static const FLinearColor White(1.f, 1.f, 1.f, 1.f);

	/** Multiplier on the whole effect radius (cage, circle, targeting, damage). 1 = original size. */
	static constexpr float AreaScale = 2.f;

	static float EaseOut(float X) { X = FMath::Clamp(X, 0.f, 1.f); return 1.f - FMath::Cube(1.f - X); }
	static float EaseIn(float X) { X = FMath::Clamp(X, 0.f, 1.f); return X * X * X; }
}

AJudgementCutActor::AJudgementCutActor()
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

	PostProcess = CreateDefaultSubobject<UPostProcessComponent>(TEXT("PostProcess"));
	PostProcess->SetupAttachment(Root);
	PostProcess->bUnbound = true;
	PostProcess->Priority = 100.f;
	PostProcess->BlendWeight = 0.f;
	FPostProcessSettings& S = PostProcess->Settings;
	S.bOverride_ColorSaturation = true;
	S.bOverride_ColorGain = true;
	S.bOverride_VignetteIntensity = true;
	S.bOverride_SceneFringeIntensity = true;
	S.bOverride_BloomIntensity = true;
}

AJudgementCutActor::FPiece& AJudgementCutActor::AddPiece(EKind Kind, UStaticMesh* Mesh, float Birth, const FLinearColor& Color)
{
	FPiece& P = Pieces.AddDefaulted_GetRef();
	P.Kind = Kind;
	P.Birth = Birth;
	P.Color = Color;

	UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
	C->SetStaticMesh(Mesh);
	C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	C->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	C->SetCastShadow(false);
	C->SetReceivesDecals(false);
	C->bAffectDynamicIndirectLighting = false;
	C->SetCanEverAffectNavigation(false);
	C->SetVisibility(false);
	C->SetupAttachment(GetRootComponent());
	C->RegisterComponent();

	P.Comp = C;
	P.MID = UMaterialInstanceDynamic::Create(FxMaterial, this);
	C->SetMaterial(0, P.MID);
	SetColor(P, 1.f, 0.f);
	return P;
}

void AJudgementCutActor::AddBeam(EKind Kind, const FVector& Start, const FVector& End, float Thickness, float Birth, const FLinearColor& Color)
{
	FPiece& P = AddPiece(Kind, CubeMesh, Birth, Color);
	P.A = Start;
	P.B = End;
	P.Thickness = Thickness;
}

void AJudgementCutActor::SetColor(FPiece& P, float Intensity, float Alpha) const
{
	if (P.MID)
	{
		P.MID->SetVectorParameterValue(TEXT("Color"),
			FLinearColor(P.Color.R * Intensity, P.Color.G * Intensity, P.Color.B * Intensity, Alpha));
	}
}

void AJudgementCutActor::GatherTargets(const FVector& Origin, float InRadius, TArray<APawn*>& OutTargets) const
{
	for (TActorIterator<APawn> It(GetWorld()); It; ++It)
	{
		APawn* Pawn = *It;
		if (Pawn == Caster || Pawn->IsPlayerControlled() || Pawn->IsHidden())
		{
			continue;
		}
		if (FVector::DistSquared(Pawn->GetActorLocation(), Origin) <= FMath::Square(InRadius))
		{
			OutTargets.Add(Pawn);
		}
	}
}

void AJudgementCutActor::SetInputLocked(bool bLocked)
{
	APlayerController* PC = CasterPC.Get();
	if (!PC || !Caster || bInputDisabled == bLocked)
	{
		return;
	}
	if (bLocked) { Caster->DisableInput(PC); } else { Caster->EnableInput(PC); }
	bInputDisabled = bLocked;
}

void AJudgementCutActor::Begin(APawn* InCaster)
{
	Caster = InCaster;
	CasterPC = InCaster ? Cast<APlayerController>(InCaster->GetController()) : nullptr;
	if (!Caster || !CubeMesh || !FxMaterial)
	{
		Destroy();
		return;
	}

	// Stage 1: the caster stops dead and raises the right arm for RaiseDuration seconds.
	// World time is still normal here; the cast proper (StartCast) begins at Time == 0.
	FreezeCaster();
	SetInputLocked(true);
	SetupCastPose();

	Time = -RaiseDuration;
	Phase = EPhase::Raise;
	SetActorTickEnabled(true);
	UE_LOG(LogTemp, Log, TEXT("JudgementCut: raise"));
}

void AJudgementCutActor::StartCast()
{
	BuildScene();

	// Freeze the world; the caster keeps moving at normal speed.
	SavedGlobalDilation = UGameplayStatics::GetGlobalTimeDilation(this);
	SavedCasterDilation = Caster->CustomTimeDilation;
	bDilationApplied = true;
	UGameplayStatics::SetGlobalTimeDilation(this, SlowDilation);
	Caster->CustomTimeDilation = 1.f / SlowDilation;

	Phase = EPhase::Draw;
	UE_LOG(LogTemp, Log, TEXT("JudgementCut: begin, %d pieces, radius %.0f"), Pieces.Num(), Radius);
}

void AJudgementCutActor::FreezeCaster()
{
	if (ACharacter* Ch = Cast<ACharacter>(Caster))
	{
		if (UCharacterMovementComponent* Move = Ch->GetCharacterMovement())
		{
			SavedMoveMode = Move->MovementMode;
			SavedCustomMode = Move->CustomMovementMode;
			Move->StopMovementImmediately();
			Move->DisableMovement(); // also kills flight / supersonic momentum
			bCasterFrozen = true;
		}
	}
}

void AJudgementCutActor::ThawCaster()
{
	TeardownCastPose();
	if (bCasterFrozen)
	{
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
}

void AJudgementCutActor::SetupCastPose()
{
	const ACharacter* Ch = Cast<ACharacter>(Caster);
	USkeletalMeshComponent* Mesh = Ch ? Ch->GetMesh() : nullptr;
	if (!Mesh || !Mesh->GetSkinnedAsset())
	{
		return;
	}
	CasterMesh = Mesh;

	// The character's own AnimBP can't be edited from code, so a poseable copy of the live
	// pose is shown instead, with the right arm overridden. The real mesh is only hidden.
	CastPose = NewObject<UPoseableMeshComponent>(this);
	CastPose->SetSkinnedAssetAndUpdate(Mesh->GetSkinnedAsset());
	CastPose->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	CastPose->SetupAttachment(Mesh->GetAttachParent());
	CastPose->RegisterComponent();
	CastPose->SetRelativeTransform(Mesh->GetRelativeTransform());
	for (int32 i = 0; i < Mesh->GetNumMaterials(); ++i)
	{
		CastPose->SetMaterial(i, Mesh->GetMaterial(i));
	}
	Mesh->SetVisibility(false, /*bPropagateToChildren=*/false);
	UpdateCastPose(0.f);
}

void AJudgementCutActor::UpdateCastPose(float Alpha)
{
	if (!CastPose || !CasterMesh)
	{
		return;
	}
	// Follow the live animation, then override the right arm.
	CastPose->CopyPoseFromSkeletalComponent(CasterMesh);
	if (Alpha <= 0.f)
	{
		return;
	}

	const FName Upper(TEXT("upperarm_r")), Lower(TEXT("lowerarm_r")), Hand(TEXT("hand_r"));
	const FVector Up = FVector::UpVector;
	const FVector Right = Caster->GetActorRightVector();
	const FVector Fwd = Caster->GetActorForwardVector();
	constexpr EBoneSpaces::Type WS = EBoneSpaces::WorldSpace;

	// Upper arm: swing from its animated direction to pointing up (slightly outward).
	{
		const FTransform U = CastPose->GetBoneTransformByName(Upper, WS);
		const FTransform L = CastPose->GetBoneTransformByName(Lower, WS);
		const FVector Cur = (L.GetLocation() - U.GetLocation()).GetSafeNormal();
		const FVector Target = (Up + Right * 0.30f + Fwd * 0.10f).GetSafeNormal();
		const FQuat Delta = FQuat::Slerp(FQuat::Identity, FQuat::FindBetweenNormals(Cur, Target), Alpha);
		CastPose->SetBoneRotationByName(Upper, (Delta * U.GetRotation()).Rotator(), WS);
	}
	// Forearm: straighten up (read again, the parent has moved).
	{
		const FTransform L = CastPose->GetBoneTransformByName(Lower, WS);
		const FTransform H = CastPose->GetBoneTransformByName(Hand, WS);
		const FVector Cur = (H.GetLocation() - L.GetLocation()).GetSafeNormal();
		const FVector Target = (Up + Right * 0.12f).GetSafeNormal();
		const FQuat Delta = FQuat::Slerp(FQuat::Identity, FQuat::FindBetweenNormals(Cur, Target), Alpha);
		CastPose->SetBoneRotationByName(Lower, (Delta * L.GetRotation()).Rotator(), WS);
	}
}

void AJudgementCutActor::TeardownCastPose()
{
	if (CastPose)
	{
		CastPose->DestroyComponent();
		CastPose = nullptr;
	}
	if (CasterMesh)
	{
		CasterMesh->SetVisibility(true, false);
		CasterMesh = nullptr;
	}
}
void AJudgementCutActor::BuildScene()
{
	using namespace JC;

	// --- Pick targets: nearest enemy and everything clustered around it ---
	FVector Forward = Caster->GetActorForwardVector();
	if (const APlayerController* PC = CasterPC.Get())
	{
		Forward = FRotator(0.f, PC->GetControlRotation().Yaw, 0.f).Vector();
	}
	const FVector CasterLoc = Caster->GetActorLocation();

	TArray<APawn*> Nearby;
	GatherTargets(CasterLoc, 3000.f, Nearby);
	APawn* Seed = nullptr;
	float Best = TNumericLimits<float>::Max();
	for (APawn* P : Nearby)
	{
		const FVector D = P->GetActorLocation() - CasterLoc;
		// Prefer what the player is looking at.
		const float Score = D.Size() * (FVector::DotProduct(D.GetSafeNormal(), Forward) > 0.f ? 1.f : 2.5f);
		if (Score < Best) { Best = Score; Seed = P; }
	}

	if (Seed)
	{
		TArray<APawn*> Cluster;
		GatherTargets(Seed->GetActorLocation(), 700.f * AreaScale, Cluster);
		FVector Sum = FVector::ZeroVector;
		for (APawn* P : Cluster) { Sum += P->GetActorLocation(); }
		Center = Sum / FMath::Max(1, Cluster.Num());
		float MaxD = 0.f;
		for (APawn* P : Cluster) { MaxD = FMath::Max(MaxD, FVector::Dist(P->GetActorLocation(), Center)); }
		Radius = FMath::Clamp(MaxD + 220.f * AreaScale, 380.f * AreaScale, 800.f * AreaScale);
	}
	else
	{
		Center = CasterLoc + Forward * 650.f * AreaScale;
		Radius = 380.f * AreaScale;
	}
	CageHalf = Radius * 0.85f;

	FHitResult Hit;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(JudgementCutGround), false, Caster);
	GroundZ = GetWorld()->LineTraceSingleByChannel(Hit, Center + FVector(0, 0, 300), Center - FVector(0, 0, 2000), ECC_WorldStatic, Params)
		? Hit.ImpactPoint.Z : Center.Z - 90.f;

	// --- Spectral swords: a spherical ring that closes in ---
	const int32 NumSwords = 12;
	for (int32 i = 0; i < NumSwords; ++i)
	{
		const float Yaw = 2.f * PI * i / NumSwords + FMath::FRandRange(-0.15f, 0.15f);
		const float Elev = FMath::DegreesToRadians(FMath::FRandRange(-25.f, 55.f));
		const FVector Dir(FMath::Cos(Yaw) * FMath::Cos(Elev), FMath::Sin(Yaw) * FMath::Cos(Elev), FMath::Sin(Elev));
		const float Birth = 0.15f + i * 0.04f;
		FPiece& Blade = AddPiece(EKind::Sword, CubeMesh, Birth, Cyan);
		Blade.A = Dir;
		Blade.Param = 0.f;
		Blade.Size = FVector(1.6f, 0.03f, 0.13f);
		FPiece& Tip = AddPiece(EKind::Sword, ConeMesh, Birth, White);
		Tip.A = Dir;
		Tip.Param = 1.f;
		Tip.Size = FVector(0.13f, 0.03f, 0.18f);
	}

	// --- Dimensional slashes through the target ---
	const int32 NumSlashes = 18;
	for (int32 i = 0; i < NumSlashes; ++i)
	{
		FVector Dir = FMath::VRand();
		if (i % 3 == 0) { Dir.Z *= 0.25f; Dir.Normalize(); }
		const FVector Offset = FMath::VRand() * FMath::FRandRange(0.f, Radius * 0.35f);
		const float HalfLen = Radius * FMath::FRandRange(0.9f, 1.5f);
		const FVector Mid = Center + Offset;
		const float Birth = DrawDuration + i * (SlashDuration / NumSlashes);
		AddBeam(EKind::Slash, Mid - Dir * HalfLen, Mid + Dir * HalfLen, FMath::FRandRange(1.6f, 3.2f), Birth, (i % 4 == 0) ? White : Cyan);
	}

	// --- Cage edges (appear after the slashes) ---
	const float H = CageHalf;
	auto Corner = [&](int32 Idx) { return Center + FVector((Idx & 1) ? H : -H, (Idx & 2) ? H : -H, (Idx & 4) ? H : -H); };
	const float CageBirth = DrawDuration + SlashDuration;
	for (int32 Idx = 0; Idx < 8; ++Idx)
	{
		for (int32 Bit = 0; Bit < 3; ++Bit)
		{
			if (!(Idx & (1 << Bit)))
			{
				AddBeam(EKind::Edge, Corner(Idx), Corner(Idx | (1 << Bit)), 3.5f, CageBirth, Blue);
			}
		}
	}
}

void AJudgementCutActor::StartShatter()
{
	using namespace JC;
	Phase = EPhase::Shatter;
	ShatterTime = Time;
	PulsesDone = 0;
	NextPulseTime = Time;

	// Time resumes.
	RestoreWorld();
	SetInputLocked(false);
	ThawCaster();

	// Shockwave
	{
		FPiece& S = AddPiece(EKind::Shock, SphereMesh, Time, White);
		S.A = Center;
	}

	// Cage faces burst into shards.
	const int32 NumShards = 90;
	for (int32 i = 0; i < NumShards; ++i)
	{
		FPiece& S = AddPiece(EKind::Shard, CubeMesh, Time, (i % 3 == 0) ? White : (i % 3 == 1 ? Cyan : Blue));
		const FVector Local = FMath::VRand();
		// Put the shard on a cube face.
		FVector Face = Local;
		const int32 Axis = FMath::RandRange(0, 2);
		Face[Axis] = (Face[Axis] >= 0.f ? 1.f : -1.f);
		S.A = Center + Face * CageHalf;
		S.Vel = (Face.GetSafeNormal() * FMath::FRandRange(500.f, 1700.f)) + FVector(0, 0, FMath::FRandRange(0.f, 350.f));
		S.B = FVector(FMath::FRandRange(0.f, 360.f), FMath::FRandRange(0.f, 360.f), FMath::FRandRange(0.f, 360.f));
		S.AngVel = FVector(FMath::FRandRange(-720.f, 720.f), FMath::FRandRange(-720.f, 720.f), FMath::FRandRange(-720.f, 720.f));
		const float W = FMath::FRandRange(0.25f, 0.9f);
		S.Size = FVector(W, FMath::FRandRange(0.25f, 0.9f), 0.02f);
		S.Param = FMath::FRandRange(0.9f, 1.5f); // lifetime
	}
}

void AJudgementCutActor::ApplyDamagePulse()
{
	TArray<APawn*> Targets;
	GatherTargets(Center, CageHalf * 1.75f, Targets);
	AController* CauserController = CasterPC.Get();
	for (APawn* P : Targets)
	{
		UGameplayStatics::ApplyDamage(P, 45.f, CauserController, Caster, UDamageType::StaticClass());
		if (PulsesDone == 0)
		{
			if (ACharacter* Ch = Cast<ACharacter>(P))
			{
				const FVector Away = (Ch->GetActorLocation() - Center).GetSafeNormal2D();
				Ch->LaunchCharacter(Away * 250.f + FVector(0, 0, 420.f), true, true);
			}
		}
	}
	++PulsesDone;
}

void AJudgementCutActor::RestoreWorld()
{
	if (!bDilationApplied)
	{
		return;
	}
	bDilationApplied = false;
	if (UWorld* World = GetWorld())
	{
		if (!World->bIsTearingDown)
		{
			UGameplayStatics::SetGlobalTimeDilation(World, SavedGlobalDilation);
		}
	}
	if (Caster)
	{
		Caster->CustomTimeDilation = SavedCasterDilation;
	}
}

void AJudgementCutActor::UpdatePiece(FPiece& P, float Real)
{
	using namespace JC;
	const float T = Time - P.Birth;
	if (T < 0.f)
	{
		return;
	}
	if (!P.bActive)
	{
		P.bActive = true;
		P.Comp->SetVisibility(true);
	}
	const float Since = (ShatterTime >= 0.f) ? (Time - ShatterTime) : -1.f;

	switch (P.Kind)
	{
	case EKind::Slash:
	case EKind::Edge:
	{
		const bool bSlash = P.Kind == EKind::Slash;
		const float GrowTime = bSlash ? 0.07f : 0.35f;
		const float Grow = EaseOut(T / GrowTime);
		const FVector Mid = (P.A + P.B) * 0.5f;
		const FVector Axis = P.B - P.A;
		const float Len = Axis.Size();
		const float Flash = FMath::Exp(-T * 12.f);
		const float Th = P.Thickness * (bSlash ? (1.f + 3.5f * Flash) : (1.f + 0.4f * FMath::Sin(Time * 9.f)));
		P.Comp->SetWorldLocationAndRotation(Mid, Axis.Rotation());
		P.Comp->SetWorldScale3D(FVector(FMath::Max(Len * Grow, 1.f) / 100.f, Th / 100.f, Th / 100.f));
		const float FadeLen = bSlash ? 0.45f : 0.30f;
		const float Fade = Since >= 0.f ? 1.f - FMath::Clamp(Since / FadeLen, 0.f, 1.f) : 1.f;
		SetColor(P, (bSlash ? 3.f + 14.f * Flash : 3.5f), Fade);
		if (Fade <= 0.f) { P.Comp->SetVisibility(false); }
		break;
	}
	case EKind::Sword:
	{
		const FVector Dir = P.A;
		float Dist;
		const float Base = Radius * 1.55f;
		if (Since >= 0.f)
		{
			Dist = Radius * 0.55f + Since * 2200.f;
		}
		else
		{
			const float Stab = EaseIn((Time - (DrawDuration + SlashDuration)) / 0.20f);
			Dist = FMath::Lerp(Base + EaseOut(T / 0.4f) * 0.f, Radius * 0.55f, Stab);
			Dist += FMath::Sin(Time * 3.f + Dir.X * 6.f) * 12.f * (1.f - Stab);
		}
		const FVector Fwd = -Dir; // blade points at the center
		const FQuat Base3 = FRotationMatrix::MakeFromX(Fwd).ToQuat();
		const FVector BladeCenter = Center + Dir * Dist;
		const float BladeLen = 100.f * 1.6f;
		if (P.Param < 0.5f)
		{
			P.Comp->SetWorldLocationAndRotation(BladeCenter, Base3);
		}
		else
		{
			const FQuat TipRot = Base3 * FRotator(-90.f, 0.f, 0.f).Quaternion();
			P.Comp->SetWorldLocationAndRotation(BladeCenter + Fwd * (BladeLen * 0.5f + 9.f), TipRot);
		}
		P.Comp->SetWorldScale3D(P.Size);
		const float In = FMath::Clamp(T / 0.25f, 0.f, 1.f);
		const float Fade = Since >= 0.f ? 1.f - FMath::Clamp(Since / 0.55f, 0.f, 1.f) : 1.f;
		SetColor(P, 6.f, In * Fade);
		if (Fade <= 0.f) { P.Comp->SetVisibility(false); }
		break;
	}
	case EKind::Disc:
	{
		const float D = P.Size.X * EaseOut(T / 0.6f);
		P.Comp->SetWorldLocationAndRotation(P.A, FRotator(0.f, Time * 25.f, 0.f));
		P.Comp->SetWorldScale3D(FVector(D / 100.f, D / 100.f, 0.01f));
		const float Fade = Since >= 0.f ? 1.f - FMath::Clamp(Since / 0.8f, 0.f, 1.f) : 1.f;
		SetColor(P, 2.5f, 0.22f * Fade);
		if (Fade <= 0.f) { P.Comp->SetVisibility(false); }
		break;
	}
	case EKind::Shard:
	{
		P.Vel *= FMath::Max(0.f, 1.f - 1.5f * Real);
		P.Vel.Z -= 350.f * Real;
		P.A += P.Vel * Real;
		P.B += P.AngVel * Real;
		const float Life = P.Param;
		const float Age = FMath::Clamp(T / Life, 0.f, 1.f);
		const float Alpha = 1.f - Age * Age;
		P.Comp->SetWorldLocationAndRotation(P.A, FRotator(P.B.X, P.B.Y, P.B.Z));
		P.Comp->SetWorldScale3D(P.Size * (Radius / 400.f) * (1.f - 0.4f * Age));
		SetColor(P, 7.f, Alpha);
		if (Age >= 1.f) { P.Comp->SetVisibility(false); }
		break;
	}
	case EKind::Shock:
	{
		const float K = FMath::Clamp(T / 0.45f, 0.f, 1.f);
		const float Diameter = FMath::Lerp(CageHalf * 0.6f, CageHalf * 4.2f, EaseOut(K));
		P.Comp->SetWorldLocationAndRotation(P.A, FQuat::Identity);
		P.Comp->SetWorldScale3D(FVector(Diameter / 100.f));
		SetColor(P, 6.f, 0.55f * (1.f - K));
		if (K >= 1.f) { P.Comp->SetVisibility(false); }
		break;
	}
	}
}

void AJudgementCutActor::UpdatePostProcess(float Real)
{
	using namespace JC;
	float Weight = FMath::Clamp(Time / 0.30f, 0.f, 1.f);
	float Flash = 0.f;
	if (ShatterTime >= 0.f)
	{
		const float Since = Time - ShatterTime;
		Flash = FMath::Exp(-Since * 5.f);
		Weight *= 1.f - FMath::Clamp((Since - 0.6f) / 1.0f, 0.f, 1.f);
	}
	FPostProcessSettings& S = PostProcess->Settings;
	S.ColorSaturation = FVector4(0.35f, 0.55f, 0.95f, 1.f);
	S.ColorGain = FVector4(0.55f + 4.f * Flash, 0.80f + 4.f * Flash, 1.55f + 4.f * Flash, 1.f);
	S.VignetteIntensity = 1.4f;
	S.SceneFringeIntensity = 2.f + 5.f * Flash;
	S.BloomIntensity = 1.5f + 6.f * Flash;
	PostProcess->BlendWeight = Weight;
}

void AJudgementCutActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (Phase == EPhase::Idle || Phase == EPhase::Done)
	{
		return;
	}

	// All timing uses real time, since the world is frozen.
	const float Real = FMath::Min(static_cast<float>(FApp::GetDeltaTime()), 0.1f);
	Time += Real;

	if (Phase == EPhase::Raise)
	{
		UpdateCastPose(JC::EaseOut((Time + RaiseDuration) / 0.45f));
		if (Time >= 0.f) { StartCast(); }
	}
	else if (CastPose)
	{
		UpdateCastPose(1.f);
	}

	if (Phase == EPhase::Draw && Time >= DrawDuration) { Phase = EPhase::Slash; }
	if (Phase == EPhase::Slash && Time >= DrawDuration + SlashDuration) { Phase = EPhase::Hold; }
	if (Phase == EPhase::Hold && Time >= DrawDuration + SlashDuration + HoldDuration) { StartShatter(); }

	if (Phase == EPhase::Shatter)
	{
		// Damage lands as a rapid flurry of hits, like the original.
		while (PulsesDone < 6 && Time >= NextPulseTime)
		{
			ApplyDamagePulse();
			NextPulseTime += 0.07f;
		}
		if (Time - ShatterTime >= FadeDuration)
		{
			Finish();
			return;
		}
	}

	// StartShatter() appends pieces; index loop stays valid.
	for (int32 i = 0; i < Pieces.Num(); ++i)
	{
		UpdatePiece(Pieces[i], Real);
	}
	UpdatePostProcess(Real);
}

void AJudgementCutActor::Finish()
{
	Phase = EPhase::Done;
	UE_LOG(LogTemp, Log, TEXT("JudgementCut: finished"));
	RestoreWorld();
	SetInputLocked(false);
	ThawCaster();
	Destroy();
}

void AJudgementCutActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// Never leave the world frozen if we are removed mid-sequence.
	RestoreWorld();
	SetInputLocked(false);
	ThawCaster();
	Super::EndPlay(EndPlayReason);
}
