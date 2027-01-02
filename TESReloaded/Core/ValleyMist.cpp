#include "ValleyMist.h"
#include "ValleyMistMath.h"
#include "FarTerrainShadowMath.h"
#include "DistantLand.h"
#include "StateTransition.h"
#include "RainMemory.h"
#include "VolumetricLightWeatherMath.h"

using namespace ValleyMistMath;
using FarTerrainShadowMath::RedrawKind;

static const float	kFromAbove[3]	= { 0.0f, 0.0f, 1.0f };
static const float	kLeastStrength	= 0.001f;	// less mist than this cannot be seen

static IDirect3DTexture9*	GroundTexture	= NULL;	// height of the land as seen from above
static IDirect3DSurface9*	GroundSurface	= NULL;
static IDirect3DSurface9*	GroundDepth		= NULL;
static IDirect3DTexture9*	WorkTexture[2]	= {};	// steps between the land and the mist map
static IDirect3DSurface9*	WorkSurface[2]	= {};
static IDirect3DTexture9*	MistTexture		= NULL;
static IDirect3DSurface9*	MistSurface		= NULL;
static IDirect3DTexture9*	PrevTexture		= NULL;
static IDirect3DSurface9*	PrevSurface		= NULL;
static IDirect3DTexture9*	NoiseTile		= NULL;	// breaks up the density of the mist

static bool				Baked				= false;
static float			BakedCenter[3];
static UInt32			BakedFingerprint	= 0;
static TESWorldSpace*	BakedWorld			= NULL;
static float			BlendProgress		= 1.0f;
static double			BlendLastMs			= 0.0;
static float			MistStrength		= 0.0f;
static bool				MapFailed			= false;	// the map could not be drawn, so the mist stays off
static WetNightMemory	Morning;	// whether this morning follows a wet night

static bool CreateTarget(IDirect3DDevice9* Device, UInt32 Size, D3DFORMAT Format, IDirect3DTexture9** Texture, IDirect3DSurface9** Surface) {
	return SUCCEEDED(Device->CreateTexture(Size, Size, 1, D3DUSAGE_RENDERTARGET, Format, D3DPOOL_DEFAULT, Texture, NULL)) &&
		SUCCEEDED((*Texture)->GetSurfaceLevel(0, Surface));
}

static bool CreateNoise(IDirect3DDevice9* Device) {
	D3DLOCKED_RECT Rect;
	if (FAILED(Device->CreateTexture(kNoiseSize, kNoiseSize, 1, 0, D3DFMT_R32F, D3DPOOL_MANAGED, &NoiseTile, NULL))) return false;
	if (FAILED(NoiseTile->LockRect(0, &Rect, NULL, 0))) return false;
	const float Cell = (float)kNoiseCells / kNoiseSize;
	for (int y = 0; y < kNoiseSize; y++) {
		float* Row = (float*)((BYTE*)Rect.pBits + y * Rect.Pitch);
		for (int x = 0; x < kNoiseSize; x++) Row[x] = TileNoise((x + 0.5f) * Cell, (y + 0.5f) * Cell);
	}
	return SUCCEEDED(NoiseTile->UnlockRect(0));
}

template <typename T> static void ReleaseAndClear(T*& Resource) {
	if (Resource) Resource->Release();
	Resource = NULL;
}

static void ReleaseMaps() {
	ReleaseAndClear(GroundSurface);
	ReleaseAndClear(GroundTexture);
	ReleaseAndClear(GroundDepth);
	for (int i = 0; i < 2; i++) {
		ReleaseAndClear(WorkSurface[i]);
		ReleaseAndClear(WorkTexture[i]);
	}
	ReleaseAndClear(MistSurface);
	ReleaseAndClear(MistTexture);
	ReleaseAndClear(PrevSurface);
	ReleaseAndClear(PrevTexture);
	ReleaseAndClear(NoiseTile);
}

/// Logs how far the drawn land lies from the real ground of the loaded cells. Reads the map back from the
/// graphics card, which stalls it, so only for ValleyMistDebug.
static void LogGroundError(IDirect3DDevice9* Device, UInt32 PieceCount, UInt32 Drawn) {
	IDirect3DSurface9* Copy = NULL;
	D3DLOCKED_RECT Rect;
	if (FAILED(Device->CreateOffscreenPlainSurface(kGroundSize, kGroundSize, D3DFMT_R32F, D3DPOOL_SYSTEMMEM, &Copy, NULL))) return;
	if (FAILED(Device->GetRenderTargetData(GroundSurface, Copy)) || FAILED(Copy->LockRect(&Rect, NULL, D3DLOCK_READONLY))) {
		Logger::Log("[ValleyMist] the land map could not be read back");
		Copy->Release();
		return;
	}
	const float Cell = 2.0f * kRadius / kGroundSize;
	const float Reach = 2.5f * 4096.0f;
	std::vector<float> Errors;
	double Sum = 0.0;
	UInt32 NoLand = 0;
	for (int Row = 0; Row < kGroundSize; Row += 4) {
		for (int Column = 0; Column < kGroundSize; Column += 4) {
			float X = BakedCenter[0] - kRadius + Column * Cell, Y = BakedCenter[1] + kRadius - Row * Cell, Ground;
			if (fabs(X - Player->pos.x) > Reach || fabs(Y - Player->pos.y) > Reach || !Tes->GetTerrainHeight(X, Y, Ground)) continue;
			float Depth = ((const float*)((const UInt8*)Rect.pBits + Row * Rect.Pitch))[Column];
			if (Depth >= 1.0f) { NoLand++; continue; }
			float Error = (0.5f - Depth) * 2.0f * FarTerrainShadowMath::kHalfDepth - Ground;
			Errors.push_back(fabs(Error));
			Sum += Error;
		}
	}
	Copy->UnlockRect();
	Copy->Release();
	std::sort(Errors.begin(), Errors.end());
	size_t Count = Errors.size();
	Logger::Log("[ValleyMist] map: %u of %u pieces, %u points (%u without land), |difference| median %.0f, 90%% %.0f, mean signed %.0f",
		Drawn, PieceCount, (UInt32)Count, NoLand, Count ? Errors[Count / 2] : 0.0f, Count ? Errors[Count * 9 / 10] : 0.0f, Count ? Sum / Count : 0.0);
}

/// Draws the land from above. Uses the shadow map shaders, which write depth: 0.5 is sea level, 1 no land.
static UInt32 DrawGround(IDirect3DDevice9* Device) {
	NiDX9RenderState* RenderState = TheRenderManager->renderState;
	ShaderConstants& Const = TheShaderManager->ShaderConst;
	D3DVIEWPORT9 Viewport = { 0, 0, (DWORD)kGroundSize, (DWORD)kGroundSize, 0.0f, 1.0f };

	FarTerrainShadowMath::BuildProjection(kFromAbove, kRadius, Const.ShadowMap.ShadowViewProj.m);
	// The shadow map shaders read these two; others need them as they were.
	const D3DXVECTOR4 ShadowData = Const.Shadow.Data;
	Const.Shadow.Data.x = 0.0f;
	Const.Shadow.Data.y = 0.0f;
	Device->SetRenderTarget(0, GroundSurface);
	Device->SetDepthStencilSurface(GroundDepth);
	Device->SetViewport(&Viewport);
	Device->Clear(0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, D3DXCOLOR(1.0f, 1.0f, 1.0f, 1.0f), 1.0f, 0);
	RenderState->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE, 0);
	RenderState->SetRenderState(D3DRS_ZWRITEENABLE, 1, 0);
	RenderState->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE, 0);
	RenderState->SetRenderState(D3DRS_ALPHABLENDENABLE, 0, 0);
	RenderState->SetVertexShader(TheShadowManager->ShadowMapVertexShader, false);
	RenderState->SetPixelShader(TheShadowManager->ShadowMapPixelShader, false);
	Device->BeginScene();
	UInt32 Drawn = DistantLand::Draw(Device, BakedCenter, 0.0f);
	Device->EndScene();
	Const.Shadow.Data = ShadowData;
	return Drawn;
}

/// Turns the land map into mist heights. False if the device state could not be saved.
static bool MakeMistMap(IDirect3DDevice9* Device) {
	EffectRecord* Effect = TheShaderManager->ValleyMistMapEffect;
	IDirect3DTexture9* Inputs[] = { GroundTexture, WorkTexture[0], WorkTexture[1], WorkTexture[0], WorkTexture[1] };
	IDirect3DSurface9* Outputs[] = { WorkSurface[0], WorkSurface[1], WorkSurface[0], WorkSurface[1], MistSurface };

	if (!TheShaderManager->CaptureDeviceState()) return false;
	TheShaderManager->SetFullScreenPassState();
	Device->BeginScene();
	for (UINT Pass = 0; Pass < 5; Pass++) {
		// Unbound first: the new target may still be the input of the pass before.
		Device->SetTexture(0, NULL);
		Device->SetRenderTarget(0, Outputs[Pass]);
		Device->SetTexture(0, Inputs[Pass]);
		Effect->RenderPass(Device, Pass, Outputs[Pass]);
	}
	Device->EndScene();
	TheShaderManager->CachedStateBlock->Apply();
	return true;
}

/// Moves a running blend on by real time.
static void AdvanceBlend(float FadeTime) {
	double NowMs = TheFrameRateManager->GetPerformance();
	double Delta = NowMs - BlendLastMs;
	BlendLastMs = NowMs;
	if (BlendProgress >= 1.0f) return;
	if (FadeTime <= 0.0f) BlendProgress = 1.0f;
	else if (Delta > 0.0) BlendProgress = min(1.0f, BlendProgress + (float)(Delta / (1000.0 * FadeTime)));
}

/// The outermost world that holds World, so that a walled city has the same morning as the land around it.
static TESWorldSpace* TopmostWorld(TESWorldSpace* World) {
	// The limit is for plugins that link worlds in a circle.
	for (int i = 0; i < 8 && World->parentWorldspace; i++) World = World->parentWorldspace;
	return World;
}

/// Strength the mist should have now in an exterior, before easing. Hour is the game hour of the day,
/// WindSpeed 0 to 1.
static float TargetStrength(TESWorldSpace* World, float Hour, float WindSpeed, double NowMs) {
	const SettingsMainStruct& Settings = TheSettingManager->SettingsMain;
	if (Settings.Develop.ValleyMistDebug >= 2) return 1.0f;

	Sky* WorldSky = Tes->sky;
	TESClimate* Climate = WorldSky->firstClimate;
	if (!Climate || !WorldSky->firstWeather) return 0.0f;

	float SunriseBegin = Climate->sunriseBegin / 6.0f;
	float Time = TimeFactor(Hour, SunriseBegin, Climate->sunriseEnd / 6.0f);
	if (Time <= 0.0f && !Settings.Develop.ValleyMistDebug) return 0.0f;

	int Day = TimeGlobals::GetGameDaysPassed();
	float Weather = WeatherFactor(TheSettingManager->MatchBasicWeather(WorldSky->firstWeather));
	if (WorldSky->secondWeather)
		Weather = std::lerp(WeatherFactor(TheSettingManager->MatchBasicWeather(WorldSky->secondWeather)), Weather, WorldSky->weatherPercent);
	bool WetNight = Morning.Update(Day, Time, Weather, TheRainMemory().RainedSince(Day * 24.0 + SunriseBegin - kBuildHours - 12.0));
	float DayValue = DayFactor(Day, TopmostWorld(World)->refID, WetNight);
	float Wind = WindFactor(WindSpeed);
	float Sun = VolumetricLightWeatherMath::HasSun(Climate->sun.ddsPath.m_data) ? 1.0f : 0.0f;
	float Strength = Time * DayValue * Weather * Wind * Sun * Settings.Main.VolumetricLightDawnMist;

	static double LastLogMs = 0.0;
	if (Settings.Develop.ValleyMistDebug && NowMs - LastLogMs >= 1000.0) {
		LastLogMs = NowMs;
		Logger::Log("[ValleyMist] day %d, hour %.2f: time %.2f, day %.2f%s, weather %.2f, wind %.2f, sun %.0f, strength %.2f",
			Day, Hour, Time, DayValue, WetNight ? " (wet night)" : "", Weather, Wind, Sun, Strength);
	}
	return Strength;
}

namespace ValleyMist {

	void Create(IDirect3DDevice9* Device) {
		bool Created = CreateTarget(Device, kGroundSize, D3DFMT_R32F, &GroundTexture, &GroundSurface) &&
			SUCCEEDED(Device->CreateDepthStencilSurface(kGroundSize, kGroundSize, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, true, &GroundDepth, NULL)) &&
			CreateTarget(Device, kMapSize, D3DFMT_A32B32G32R32F, &WorkTexture[0], &WorkSurface[0]) &&
			CreateTarget(Device, kMapSize, D3DFMT_A32B32G32R32F, &WorkTexture[1], &WorkSurface[1]) &&
			CreateTarget(Device, kMapSize, D3DFMT_G16R16F, &MistTexture, &MistSurface) &&
			CreateTarget(Device, kMapSize, D3DFMT_G16R16F, &PrevTexture, &PrevSurface) &&
			CreateNoise(Device);
		if (Created) return;
		Logger::Log("[ValleyMist] map allocation FAILED: there is no mist in valleys");
		ReleaseMaps();
	}

	IDirect3DTexture9* Texture() {
		return MistTexture;
	}

	IDirect3DTexture9* PreviousTexture() {
		return PrevTexture;
	}

	IDirect3DTexture9* NoiseTexture() {
		return NoiseTile;
	}

	void ResetMorning() {
		Morning.Reset();
	}

	bool Visible() {
		return Baked && MistStrength > 0.0f;
	}

	void UpdateConstants(ShaderConstants& ShaderConst) {
		static StateTransition<7> Transition;
		static TESWorldSpace* LastWorld = NULL;
		static double LastMs = 0.0;

		double NowMs = TheFrameRateManager->GetPerformance();
		double Seconds = max(0.0, (NowMs - LastMs) / 1000.0);
		LastMs = NowMs;
		TESWorldSpace* World = Player->GetWorldSpace();
		if (World != LastWorld) Transition.Reset();
		LastWorld = World;

		const D3DXVECTOR4& Shade = ShaderConst.fogColor;
		const D3DXVECTOR4& Sun = ShaderConst.sunColor;
		float Horizon = FarTerrainShadowMath::HorizonFade(ShaderConst.ShadowMap.ShadowLightDir.z);
		float Values[7] = { World && !MapFailed ? TargetStrength(World, ShaderConst.GameTime.y, ShaderConst.currentwindSpeed, NowMs) : 0.0f,
			Shade.x, Shade.y, Shade.z, Sun.x * Horizon, Sun.y * Horizon, Sun.z * Horizon };
		Transition.Advance(Values, Seconds, TheSettingManager->SettingsMain.Main.VolumetricLightFadeTime);

		MistStrength = Values[0] < kLeastStrength ? 0.0f : Values[0];
		ShaderConst.ValleyMist.Data.x = MistStrength;
		ShaderConst.ValleyMist.Shade = D3DXVECTOR4(Values[1], Values[2], Values[3], 0.0f);
		ShaderConst.ValleyMist.Light = D3DXVECTOR4(Values[4], Values[5], Values[6], 0.0f);
	}

	void UpdateMap(IDirect3DDevice9* Device) {
		TESWorldSpace* World = Player->GetWorldSpace();
		if (MistStrength <= 0.0f || !World || World != BakedWorld) Baked = false;
		if (MistStrength <= 0.0f || !World || !MistTexture || !TheSettingManager->SettingsMain.Effects.VolumetricLight) return;
		if (!TheShaderManager->ValleyMistMapEffect || !TheShadowManager->ShadowMapVertexShader || !TheShadowManager->ShadowMapPixelShader) return;

		const std::vector<NiGeometry*>& Pieces = DistantLand::Collect();
		float FadeTime = TheSettingManager->SettingsShadows.FarTerrain.FadeTime;
		AdvanceBlend(FadeTime);
		D3DXVECTOR4& Data = TheShaderManager->ShaderConst.ValleyMist.Data;
		Data.y = BlendProgress;
		// While the landscape is being swapped there can be no pieces at all: the last map still holds then.
		if (Pieces.empty()) return;

		UInt32 Loaded = DistantLand::Fingerprint();
		float Position[3] = { Player->pos.x, Player->pos.y, 0.0f };
		RedrawKind Redraw = FarTerrainShadowMath::ChooseRedraw(Baked, Loaded != BakedFingerprint, FadeTime > 0.0f, BlendProgress < 1.0f,
			BakedCenter, kFromAbove, Position, kFromAbove, kRadius);
		if (Redraw == FarTerrainShadowMath::RedrawNone) return;

		bool Blend = Redraw == FarTerrainShadowMath::RedrawBlend && SUCCEEDED(Device->StretchRect(MistSurface, NULL, PrevSurface, NULL, D3DTEXF_NONE));
		BakedCenter[0] = SnapToGrid(Position[0]);
		BakedCenter[1] = SnapToGrid(Position[1]);
		BakedCenter[2] = 0.0f;
		UInt32 Drawn = DrawGround(Device);
		if (!MakeMistMap(Device)) {
			Logger::Log("[ValleyMist] the device state could not be saved: there is no mist in valleys");
			MapFailed = true;
			return;
		}
		// A drawn texel holds the land at its corner, hence the half texel.
		const float HalfTexel = kRadius / kGroundSize;
		ShaderConstants::ValleyMistStruct& Const = TheShaderManager->ShaderConst.ValleyMist;
		if (Blend) Const.WindowPrev = Const.Window;
		Const.Window = D3DXVECTOR4(BakedCenter[0] - HalfTexel, BakedCenter[1] + HalfTexel, 1.0f / (2.0f * kRadius), 0.0f);
		BlendProgress = Data.y = Blend ? 0.0f : 1.0f;
		BakedFingerprint = Loaded;
		BakedWorld = World;
		Baked = true;
		if (TheSettingManager->SettingsMain.Develop.ValleyMistDebug) LogGroundError(Device, Pieces.size(), Drawn);
	}

}
