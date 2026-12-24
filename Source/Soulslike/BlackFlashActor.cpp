#include "BlackFlashActor.h"

#include "Components/PostProcessComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "UObject/ConstructorHelpers.h"

static TAutoConsoleVariable<float> CVarBFDebugPhase(
	TEXT("bf.DebugPhase"), -1.f,
	TEXT("Developer: >= 0 freezes the Black Flash at that many seconds so a single moment of it can be inspected (the effect then never ends)."),
	ECVF_Default);

namespace BF
{
	constexpr float FramesEnd = 0.20f; // end of the three impact stills (real seconds)
	static const FLinearColor Black(0.f, 0.f, 0.f, 1.f);
	static const FLinearColor Red(1.00f, 0.06f, 0.05f, 1.f);
	static const FLinearColor HotRed(1.00f, 0.30f, 0.25f, 1.f);
	static const FLinearColor Crimson(0.80f, 0.00f, 0.03f, 1.f);

	// Lightning is re-rolled in quick bursts, which is what makes it crackle instead of sit there.
	static constexpr int32 NumWaves = 6;
	static constexpr float WaveTime[NumWaves] = { 0.00f, 0.04f, 0.085f, 0.14f, 0.21f, 0.30f };
	static constexpr int32 WaveBolts[NumWaves] = { 8, 7, 6, 4, 3, 2 };
	static const FLinearColor WhiteHot(1.00f, 0.80f, 0.72f, 1.f);

	// Keeps a direction out of the half-space behind the impact (towards the puncher and the camera).
	static FVector AwayFrom(const FVector& Dir, const FVector& Forward)
	{
		const float D = FVector::DotProduct(Dir, Forward);
		if (D >= 0.1f) { return Dir; }
		return (Dir - Forward * D + Forward * FMath::FRandRange(0.1f, 0.5f)).GetSafeNormal();
	}

	static float EaseOut(float X) { X = FMath::Clamp(X, 0.f, 1.f); return 1.f - FMath::Cube(1.f - X); }
}

ABlackFlashActor::ABlackFlashActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeFinder(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereFinder(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> MatFinder(TEXT("/Engine/EngineDebugMaterials/M_SimpleUnlitTranslucent.M_SimpleUnlitTranslucent"));
	CubeMesh = CubeFinder.Object;
	SphereMesh = SphereFinder.Object;
	FxMaterial = MatFinder.Object;
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> ImpactFinder(TEXT("/Game/BlackFlash/M_ImpactFrame.M_ImpactFrame"));
	if (ImpactFinder.Succeeded()) { ImpactMaterial = ImpactFinder.Object; }

	PostProcess = CreateDefaultSubobject<UPostProcessComponent>(TEXT("PostProcess"));
	PostProcess->SetupAttachment(Root);
	PostProcess->bUnbound = true;
	PostProcess->Priority = 90.f;
	PostProcess->BlendWeight = 0.f;
	FPostProcessSettings& S = PostProcess->Settings;
	S.bOverride_ColorSaturation = true;
	S.bOverride_ColorGain = true;
	S.bOverride_VignetteIntensity = true;
	S.bOverride_SceneFringeIntensity = true;
	S.bOverride_BloomIntensity = true;
}

ABlackFlashActor::FPiece& ABlackFlashActor::AddPiece(EKind Kind, UStaticMesh* Mesh, float Birth, float Life,
	const FLinearColor& Color, float Intensity, float Alpha)
{
	FPiece& P = Pieces.AddDefaulted_GetRef();
	P.Kind = Kind;
	P.Birth = Birth;
	P.Life = Life;
	P.Color = Color;
	P.Intensity = Intensity;
	P.Alpha = Alpha;
	P.Seed = FMath::FRand() * 100.f;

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
	return P;
}

void ABlackFlashActor::MakeJaggedLine(const FVector& Start, const FVector& End, int32 Levels, float Roughness, TArray<FVector>& Out)
{
	Out.Reset();
	Out.Add(Start);
	Out.Add(End);
	float Offset = FVector::Dist(Start, End) * Roughness;
	for (int32 Level = 0; Level < Levels; ++Level)
	{
		TArray<FVector> Next;
		Next.Reserve(Out.Num() * 2);
		for (int32 i = 0; i + 1 < Out.Num(); ++i)
		{
			const FVector A = Out[i], B = Out[i + 1];
			const FVector Dir = (B - A).GetSafeNormal();
			const FVector Perp = FVector::CrossProduct(Dir, FMath::VRand()).GetSafeNormal();
			Next.Add(A);
			Next.Add((A + B) * 0.5f + Perp * FMath::FRandRange(-1.f, 1.f) * Offset);
		}
		Next.Add(Out.Last());
		Out = MoveTemp(Next);
		Offset *= 0.55f;
	}
}

void ABlackFlashActor::AddPolyline(const TArray<FVector>& Points, float RootWidth, float Birth, float Life, bool bHotCore)
{
	using namespace BF;
	const int32 Segs = Points.Num() - 1;
	for (int32 k = 0; k < Segs; ++k)
	{
		const float Taper = 1.f - 0.82f * (static_cast<float>(k) / FMath::Max(1, Segs - 1));
		const float W = RootWidth * Taper;
		const float SegBirth = Birth + k * 0.004f; // the bolt "draws" outward in a few milliseconds
		// Black body of the bolt, wider than the glow so the red reads as an edge.
		// Wide soft red glow around the main bolts of the first waves (the blinding part of the flash).
		if (bHotCore && Birth < 0.12f)
		{
			FPiece& Glow = AddPiece(EKind::Beam, CubeMesh, SegBirth, Life, Red, 9.f, 0.28f);
			Glow.A = Points[k]; Glow.B = Points[k + 1]; Glow.Width = W * 6.5f;
		}
		FPiece& Body = AddPiece(EKind::Beam, CubeMesh, SegBirth, Life, Black, 1.f, 0.95f);
		Body.A = Points[k]; Body.B = Points[k + 1]; Body.Width = W * 2.6f;
		FPiece& Core = AddPiece(EKind::Beam, CubeMesh, SegBirth, Life, bHotCore ? HotRed : Red, bHotCore ? 38.f : 22.f, 1.f);
		Core.A = Points[k]; Core.B = Points[k + 1]; Core.Width = W * 1.15f;
		if (bHotCore)
		{
			// White-hot filament down the middle: the part that actually looks like electricity.
			FPiece& Hot = AddPiece(EKind::Beam, CubeMesh, SegBirth, Life, WhiteHot, 48.f, 1.f);
			Hot.A = Points[k]; Hot.B = Points[k + 1]; Hot.Width = W * 0.38f;
		}
	}
}

void ABlackFlashActor::AddBolt(const FVector& Dir, float Length, float Birth, float Life, float Width)
{
	TArray<FVector> Main;
	MakeJaggedLine(Origin, Origin + Dir * Length, 3, 0.21f, Main);
	AddPolyline(Main, Width, Birth, Life, true);

	// Forks: a couple of thinner, shorter branches off the main run.
	for (int32 b = 0; b < 2; ++b)
	{
		const int32 From = FMath::RandRange(2, Main.Num() - 3);
		const FVector BranchDir = BF::AwayFrom((Dir + FMath::VRand() * 0.9f).GetSafeNormal(), Forward);
		TArray<FVector> Branch;
		MakeJaggedLine(Main[From], Main[From] + BranchDir * Length * FMath::FRandRange(0.3f, 0.5f), 2, 0.26f, Branch);
		AddPolyline(Branch, Width * 0.6f, Birth + From * 0.004f, Life * 0.85f, false);
	}
}

void ABlackFlashActor::SpawnWave(int32 WaveIndex)
{
	using namespace BF;
	if (Style.BoltScale <= 0.f)
	{
		return;
	}
	const int32 Count = FMath::Max(1, FMath::RoundToInt(WaveBolts[WaveIndex] * Style.BoltScale));
	for (int32 i = 0; i < Count; ++i)
	{
		FVector Dir = FMath::VRand();
		if (i % 2 == 0) { Dir = (Forward + Dir * 0.7f).GetSafeNormal(); } // half of them drive along the punch
		Dir = AwayFrom(Dir, Forward);
		const float Length = FMath::FRandRange(220.f, WaveIndex < 2 ? 680.f : 460.f) * Style.Scale;
		const float Life = (WaveIndex == 0) ? FMath::FRandRange(0.2f, 0.32f) : FMath::FRandRange(0.1f, 0.19f);
		AddBolt(Dir, Length, Time + FMath::FRandRange(0.f, 0.012f), Life, FMath::FRandRange(1.6f, 2.7f) * Style.Scale);
	}
}

void ABlackFlashActor::Begin(const FVector& Location, const FVector& Direction, const FBlackFlashStyle& InStyle)
{
	using namespace BF;
	if (!CubeMesh || !SphereMesh || !FxMaterial)
	{
		Destroy();
		return;
	}
	Style = InStyle;
	Origin = Location;
	Forward = Direction.GetSafeNormal();

	// Custom impact frames: a post-process material that is driven every tick (see UpdateImpactFrames).
	if (ImpactMaterial && Style.bImpactFrames)
	{
		ImpactMID = UMaterialInstanceDynamic::Create(ImpactMaterial, this);
		float CX = 0.5f, CY = 0.5f;
		if (APlayerController* PCtl = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr)
		{
			int32 VX = 0, VY = 0;
			FVector2D Screen;
			PCtl->GetViewportSize(VX, VY);
			if (VX > 0 && VY > 0 && PCtl->ProjectWorldLocationToScreen(Origin, Screen, false))
			{
				CX = FMath::Clamp(Screen.X / VX, 0.f, 1.f);
				CY = FMath::Clamp(Screen.Y / VY, 0.f, 1.f);
			}
		}
		ImpactMID->SetScalarParameterValue(TEXT("CenterX"), CX);
		ImpactMID->SetScalarParameterValue(TEXT("CenterY"), CY);
		ImpactMID->SetScalarParameterValue(TEXT("Seed"), FMath::FRandRange(1.f, 50.f));
		PostProcess->Settings.AddBlendable(ImpactMID, 1.f);
	}

	// Small dark core that punches out and collapses, with a thin red shell around it.
	if (Style.bBurst)
	{
	if (!Style.bRingOnly)
	{
		AddPiece(EKind::Core, SphereMesh, 0.f, 0.40f, Black, 1.f, 0.95f);
		AddPiece(EKind::Shell, SphereMesh, 0.f, 0.22f, Red, 7.f, 0.35f);
	}

	// Flat shockwave ring facing the camera (black body, red edge).
	FVector CamLoc = Origin - Forward * 300.f;
	if (const APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr)
	{
		FRotator CamRot;
		PC->GetPlayerViewPoint(CamLoc, CamRot);
	}
	const FVector Normal = (CamLoc - Origin).GetSafeNormal();
	FVector U = FVector::CrossProduct(Normal, FVector::UpVector).GetSafeNormal();
	if (U.IsNearlyZero()) { U = FVector::RightVector; }
	const FVector V = FVector::CrossProduct(Normal, U);
	const int32 RingSegs = 28;
	for (int32 i = 0; i < RingSegs; ++i)
	{
		for (int32 Layer = 0; Layer < 2; ++Layer)
		{
			FPiece& R = AddPiece(EKind::Ring, CubeMesh, 0.f, Style.RingLife, Layer == 0 ? Black : Red, Layer == 0 ? 1.f : 11.f, Layer == 0 ? 0.9f : 1.f);
			R.Vel = U; R.Spin = V;
			R.B = FVector(2.f * PI * i / RingSegs, 2.f * PI * (i + 1) / RingSegs, 0.f);
			R.Width = Layer == 0 ? 7.f : 2.4f;
		}
	}

	}

	SpawnWave(0);
	NextWave = 1;

	// Thin streaks flying off the impact, red-hot and black.
	for (int32 i = 0; Style.bBurst && !Style.bRingOnly && i < 30; ++i)
	{
		const bool bRed = (i % 3) != 0;
		FPiece& S = AddPiece(EKind::Spark, CubeMesh, FMath::FRandRange(0.f, 0.03f), FMath::FRandRange(0.28f, 0.6f),
			bRed ? HotRed : Black, bRed ? 14.f : 1.f, 1.f);
		S.A = Origin;
		S.Vel = AwayFrom(FMath::VRand(), Forward) * FMath::FRandRange(500.f, 1900.f) * Style.Scale + Forward * 450.f * Style.Scale;
		S.Width = FMath::FRandRange(26.f, 80.f) * Style.Scale; // streak length
	}

	// Brief hit-stop, unless time is already being manipulated (e.g. Fist Barrage).
	if (Style.HitStop > 0.f && FMath::IsNearlyEqual(UGameplayStatics::GetGlobalTimeDilation(this), 1.f, 0.001f))
	{
		SavedDilation = 1.f;
		bHitStopActive = true;
		UGameplayStatics::SetGlobalTimeDilation(this, HitStopDilation);
	}

	SetActorTickEnabled(true);
}

void ABlackFlashActor::RestoreTime()
{
	if (bHitStopActive)
	{
		bHitStopActive = false;
		if (UWorld* World = GetWorld())
		{
			if (!World->bIsTearingDown)
			{
				UGameplayStatics::SetGlobalTimeDilation(World, SavedDilation);
			}
		}
	}
}

void ABlackFlashActor::PlaceBeam(FPiece& P, const FVector& From, const FVector& To, float Width, float Grow) const
{
	const FVector Axis = (To - From) * Grow;
	P.Comp->SetWorldLocationAndRotation(From + Axis * 0.5f, (To - From).Rotation());
	P.Comp->SetWorldScale3D(FVector(FMath::Max(Axis.Size(), 0.5f) / 100.f, Width / 100.f, Width / 100.f));
}

void ABlackFlashActor::UpdatePiece(FPiece& P, float Real)
{
	using namespace BF;
	const float T = Time - P.Birth;
	if (T < 0.f)
	{
		return;
	}
	const float K = FMath::Clamp(T / P.Life, 0.f, 1.f);
	if (K >= 1.f)
	{
		if (P.bShown) { P.Comp->SetVisibility(false); P.bShown = false; }
		return;
	}
	if (!P.bShown)
	{
		P.bShown = true;
		P.Comp->SetVisibility(true);
	}

	float Alpha = P.Alpha;
	float Intensity = P.Intensity;

	switch (P.Kind)
	{
	case EKind::Core:
	{
		// Punches out in a few frames, then collapses to nothing.
		const float Grow = EaseOut(T / 0.06f);
		const float Collapse = (K < 0.35f) ? 1.f : 1.f - EaseOut((K - 0.35f) / 0.65f);
		const float D = 140.f * Style.Scale * Grow * Collapse;
		P.Comp->SetWorldLocationAndRotation(Origin + Forward * 30.f * Style.Scale, FQuat::Identity);
		P.Comp->SetWorldScale3D(FVector(FMath::Max(D, 0.1f) / 100.f));
		break;
	}
	case EKind::Shell:
	{
		const float D = FMath::Lerp(90.f, 320.f, EaseOut(K)) * Style.Scale;
		P.Comp->SetWorldLocationAndRotation(Origin + Forward * (D * 0.3f), FQuat::Identity); // grows away from the puncher
		P.Comp->SetWorldScale3D(FVector(D / 100.f));
		Alpha *= 1.f - K;
		break;
	}
	case EKind::Ring:
	{
		const float R = (30.f + EaseOut(K) * 250.f) * Style.Scale;
		const FVector A = Origin + (P.Vel * FMath::Cos(P.B.X) + P.Spin * FMath::Sin(P.B.X)) * R;
		const FVector B = Origin + (P.Vel * FMath::Cos(P.B.Y) + P.Spin * FMath::Sin(P.B.Y)) * R;
		PlaceBeam(P, A, B, P.Width * (1.f - K), 1.f);
		Alpha *= 1.f - K * K;
		break;
	}
	case EKind::Beam:
	{
		PlaceBeam(P, P.A, P.B, P.Width, EaseOut(T / 0.025f));
		// Electric flicker: brightness jumps around, and the bolt is gone before it can look static.
		Intensity *= 0.6f + 0.4f * FMath::Sin(Time * 260.f + P.Seed * 37.f);
		Alpha *= (K < 0.55f) ? 1.f : 1.f - (K - 0.55f) / 0.45f;
		break;
	}
	case EKind::Spark:
	{
		P.Vel *= FMath::Max(0.f, 1.f - 2.2f * Real);
		P.Vel.Z -= 300.f * Real;
		P.A += P.Vel * Real;
		const float Speed = P.Vel.Size();
		const float Len = P.Width * FMath::Clamp(Speed / 800.f, 0.35f, 1.4f);
		P.Comp->SetWorldLocationAndRotation(P.A, P.Vel.Rotation());
		P.Comp->SetWorldScale3D(FVector(Len / 100.f, 1.6f / 100.f, 1.6f / 100.f));
		Alpha *= 1.f - K * K;
		break;
	}
	}

	P.MID->SetVectorParameterValue(TEXT("Color"),
		FLinearColor(P.Color.R * Intensity, P.Color.G * Intensity, P.Color.B * Intensity, Alpha));
}

void ABlackFlashActor::UpdateImpactFrames()
{
	if (!ImpactMID)
	{
		return;
	}
	// Three stills in the first ~0.11 s, like an anime impact frame: inverted, then positive, then red.
	// All three are built from the shockwave-distorted, glitch-sliced scene, so the silhouettes are warped.
	float FrameMix = 0.f, Invert = 0.f, RedMix = 0.f;
	// Stills: 0.06 + 0.06 + 0.08 s, then a 0.10 s dissolve. Short enough that combat stays snappy.
	const float FS = Style.FrameScale;
	const float End = BF::FramesEnd * FS;
	if (Time < 0.060f * FS)      { FrameMix = 1.f; Invert = 1.f; }
	else if (Time < 0.120f * FS) { FrameMix = 1.f; }
	else if (Time < End)         { FrameMix = 1.f; RedMix = 1.f; }
	else                         { FrameMix = 1.f - BF::EaseOut((Time - End) / (0.10f * FS)); RedMix = 1.f; }

	const float Decay = FMath::Exp(-Time * 5.f);
	ImpactMID->SetScalarParameterValue(TEXT("FrameMix"), FrameMix);
	ImpactMID->SetScalarParameterValue(TEXT("Invert"), Invert);
	ImpactMID->SetScalarParameterValue(TEXT("RedMix"), RedMix);
	ImpactMID->SetScalarParameterValue(TEXT("Distort"), 1.4f * Decay);
	ImpactMID->SetScalarParameterValue(TEXT("Ring"), Time * 2.4f);
	ImpactMID->SetScalarParameterValue(TEXT("Slice"), FMath::Exp(-Time * 16.f));
	ImpactMID->SetScalarParameterValue(TEXT("CA"), FMath::Exp(-Time * 7.f));
	ImpactMID->SetScalarParameterValue(TEXT("EdgeGlow"), Time < End ? 0.f : FMath::Clamp(1.f - (Time - End) / 0.55f, 0.f, 1.f));
}

void ABlackFlashActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	using namespace BF;

	const float Real = FMath::Min(static_cast<float>(FApp::GetDeltaTime()), 0.1f);
	const float Dbg = CVarBFDebugPhase.GetValueOnGameThread();
	if (Dbg >= 0.f) { Time = Dbg; } else { Time += Real; }

	if (bHitStopActive && Time >= Style.HitStop)
	{
		RestoreTime();
	}
	while (NextWave < NumWaves && Time >= WaveTime[NextWave])
	{
		SpawnWave(NextWave++);
	}

	for (int32 i = 0; i < Pieces.Num(); ++i) // SpawnWave appends while we are not iterating
	{
		UpdatePiece(Pieces[i], Real);
	}

	// Screen: impact frames (custom post-process material), then a drop into dark red that fades over the effect.
	UpdateImpactFrames();
	FPostProcessSettings& S = PostProcess->Settings;
	const float FramesEndT = BF::FramesEnd * Style.FrameScale;
	const bool bFrames = Style.bImpactFrames && Time < FramesEndT;
	if (bFrames)
	{
		// Neutral grade: the frames read their silhouettes from the plain scene.
		S.ColorGain = FVector4(1.f, 1.f, 1.f, 1.f);
		S.ColorSaturation = FVector4(1.f, 1.f, 1.f, 1.f);
		S.VignetteIntensity = 0.f;
		S.SceneFringeIntensity = 0.f;
		S.BloomIntensity = 0.675f;
		PostProcess->BlendWeight = 1.f; // (this also carries the impact-frame material)
	}
	else
	{
		S.ColorGain = FVector4(0.50f, 0.18f, 0.18f, 1.f);
		S.ColorSaturation = FVector4(0.55f, 0.30f, 0.30f, 1.f);
		S.VignetteIntensity = 1.8f;
		S.SceneFringeIntensity = 3.f;
		S.BloomIntensity = 5.f;
		const float GradeStart = Style.bImpactFrames ? FramesEndT : 0.f;
		PostProcess->BlendWeight = Style.bGrade ? FMath::Exp(-(Time - GradeStart) * 4.5f) : 0.f;
	}	if (Time >= Style.Duration && Dbg < 0.f)
	{
		Destroy();
	}
}

void ABlackFlashActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	RestoreTime(); // never leave time slowed if removed mid-hit-stop
	Super::EndPlay(EndPlayReason);
}
