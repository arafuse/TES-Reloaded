#include <algorithm>
#include <cmath>
#include <list>
#include <set>
#include <string>
#include <thread>
#include <unordered_set>
#include <sstream>
#if defined(OBLIVION)
#include "TreeCollision.h"
#include "OcclusionCulling.h"
#include "LightMerge.h"
#include "FarTerrainShadow.h"
#include "ValleyMist.h"
#include "StateTransition.h"
#endif
#if defined(NEWVEGAS)
#define RenderStateArgs 0, 0
#define kRockParams 0x01200658
#define kRustleParams 0x01200668
#define kWindMatrixes 0x01200688
#define kShadowSceneNode 0x011F91C8
static const UInt32 kRenderShadowMapHook = 0x00870C39;
static const UInt32 kRenderShadowMapReturn = 0x00870C41;
static const UInt32 kAddCastShadowFlagHook = 0x0050DD06;
static const UInt32 kAddCastShadowFlagReturn = 0x0050DD0B;
static const UInt32 kEditorCastShadowFlagHook = 0x00000000;
static const UInt32 kEditorCastShadowFlagReturn = 0x00000000;
static const UInt32 kLeavesNodeName = 0x0066A115;
static const UInt32 kLeavesNodeNameReturn = 0x0066A11E;
static const void* VFTNiNode = (void*)0x0109B5AC;
static const void* VFTBSFadeNode = (void*)0x010A8F90;
static const void* VFTBSFaceGenNiNode = (void*)0x010660DC;
static const void* VFTBSTreeNode = (void*)0x010668E4;
static const void* VFTNiTriShape = (void*)0x0109D454;
static const void* VFTNiTriStrips = (void*)0x0109CD44;
static const void* VFTNiLODNode = (void*)0x00000000; // TODO: NewVegas/Skyrim NiLODNode vtable unknown; this fork builds OBLIVION only
static const void* VFTSpeedTreeBranchShaderProperty = (void*)0x00000000; // TODO: unknown; NewVegas identifies lighting properties by type, not vtable
#elif defined(OBLIVION)
#define RenderStateArgs 0
#define kRockParams 0x00B46778
#define kRustleParams 0x00B46788
#define kWindMatrixes 0x00B467B8
#define kShadowSceneNode 0x00B42F54
static const UInt32 kRenderShadowMapHook = 0x0040C919;
static const UInt32 kRenderShadowMapReturn = 0x0040C920;
static const UInt32 kAddCastShadowFlagHook = 0x004B1A25;
static const UInt32 kAddCastShadowFlagReturn = 0x004B1A2A;
static const UInt32 kEditorCastShadowFlagHook = 0x005498DD;
static const UInt32 kEditorCastShadowFlagReturn = 0x005498E3;
static const void* VFTNiNode = (void*)0x00A7E38C;
static const void* VFTBSFadeNode = (void*)0x00A3F944;
static const void* VFTBSFaceGenNiNode = (void*)0x00A64F5C;
static const void* VFTBSTreeNode = (void*)0x00A65854;
static const void* VFTNiTriShape = (void*)0x00A7ED5C;
static const void* VFTNiTriStrips = (void*)0x00A7F27C;
static const void* VFTNiLODNode = (void*)0x00A7F97C; // NiLODNode (NiSwitchNode/NiNode subclass) — holds LOD levels; must be recursed so LOD meshes cast shadows
static const void* VFTSpeedTreeBranchShaderProperty = (void*)0x00A92A94; // the property the stock STB branch shaders drive; identifies wind-bent trunk geometry
#endif
#define ShadowMapObjectMinBound 10.0f
#define ShadowInstanceStride   48 // 3 float4 columns of the world matrix per instance
#define ShadowInstanceMinCount 4  // minimum group size worth batching via hardware instancing

#if defined(NEWVEGAS) || defined(OBLIVION)

// --- Lightweight per-phase CPU profiler (Develop.ProfileShadows) --------------
// Wall-clock (QueryPerformanceCounter) timing of the shadow phases, accumulated
// across frames and averaged to the log every ReportFrames frames. Phases that
// issue D3D9 draws measure CPU *submission* cost (driver call overhead), NOT GPU
// execution — which is exactly the signal we want for deciding which scene-graph
// traversal / cull / matrix work is worth moving off the render thread. The RAII
// scope does no QPC calls when disabled, so it is free in normal builds.
namespace {
	enum ShadowPhase {
		Phase_BuildGeoItems,   // BuildExteriorGeoItems: grid walk + flatten + matrices (pure CPU)
		Phase_PassNear,        // RenderShadowMap(MapNear):  cull + draw submission
		Phase_PassFar,         // RenderShadowMap(MapFar)
		Phase_PassOrtho,       // RenderShadowMap(MapOrtho)
		Phase_PassSkin,        // RenderShadowMap(MapSkin)
		Phase_ExtTotal,        // whole RenderExteriorShadows
		Phase_IntClassify,     // cube-map ref gathering + per-light classification (pure CPU)
		Phase_IntCubeRender,   // cube-map face draw submission
		Phase_IntTotal,        // whole RenderInteriorShadows
		Phase_PointClassify,   // point-light ref walk + per-slot classification (pure CPU)
		Phase_PointBake,       // point-light cube face draw submission
		Phase_PointTotal,      // whole RenderPointShadows (interiors AND exteriors)
		Phase_FrameTotal,      // exterior + interior for one frame
		Phase_StaticMoveCheck, // RedrawMovedStaticRegions: fingerprint walk + any in-place redraws
		Phase_TreeComposite,   // CompositeDynamicTrees: static copy + tree collection + draw submission
		Phase_TreeDraw,        // ...of which RenderShadowMap's tree draw submission
		// Skinned draws (RenderSkinnedGeo, every pass), split by stage:
		Phase_SkinBones,       // CalculateBoneMatrixes + skin-to-world copy, once per skinned geometry
		Phase_SkinPack,        // PackSkinnedGeometryBuffer, per partition
		Phase_SkinSetup,       // bone upload, streams and SetCT, per partition (2 calls each)
		Phase_SkinDraw,        // DrawGeoArrays, per partition
		Phase_RigidPack,       // PackGeometryBuffer in Render()'s rigid path, every pass
		Phase_COUNT
	};
	const char* const ShadowPhaseNames[Phase_COUNT] = {
		"BuildGeoItems", "Pass:Near", "Pass:Far", "Pass:Ortho", "Pass:Skin",
		"ExtTotal", "Int:Classify", "Int:CubeRender", "IntTotal",
		"Point:Classify", "Point:Bake", "PointTotal", "FrameTotal", "Ext:MoveCheck",
		"Ext:Trees", "Ext:TreesDraw",
		"Skin:Bones", "Skin:Pack", "Skin:Setup", "Skin:Draw", "Rigid:Pack"
	};
	// Per-frame counters: how the submission cost breaks down (draws, batches, cache hits).
	enum ShadowCounter {
		Cnt_DrawCalls,        // DrawIndexedPrimitive calls issued (all shadow paths)
		Cnt_DrawCallsCube,    // ...of which issued by the cube/point-light path (statics + actors)
		Cnt_DrawCallsCubeActor, // ...of which the actor sub-path (RenderActorFaces, all 6 faces uncull'd)
		Cnt_RenderCallsCube,  // Render() invocations in the cube path (= STATIC meshes drawn, summed over 6 faces)
		Cnt_CubeActorGeo,     // RenderActor invocations (= actor sub-geometries drawn, ×6 faces each)
		Cnt_InstancedDraws,   // directional instanced-batch draws (each batches many objects)
		Cnt_CubeLightsDrawn,  // cube lights redrawn this frame (6 faces each)
		Cnt_CubeLightsCached, // cube lights skipped via the static-map tracker
		// Directional (Near/Far/Ortho/Skin) instancing diagnostics, summed over the 4 passes:
		Cnt_DirTerrainDraws,    // DrawIndexedPrimitive issued by terrain (never instanced)
		Cnt_DirItemsInstanced,  // ref items routed to AddInstance (instanceable, not alpha-excluded)
		Cnt_DirItemsImmNonInst, // ref items drawn immediately because NOT instanceable (skinned/leaf/no decl)
		Cnt_DirItemsImmAlpha,   // ref items drawn immediately because alpha-masked in an alpha pass
		Cnt_DirGroups,          // distinct instance groups formed (= unique repeated meshes)
		Cnt_DirInstancedItems,  // items actually covered by an instanced batch (group >= min, has decl)
		Cnt_DirFallbackItems,   // instanceable items drawn per-object anyway (group < min, or no decl)
		// Point-light shadow cubes (unified interior/exterior path):
		Cnt_PointCandidates,    // lights passing the candidate filter this frame
		Cnt_PointSlotsActive,   // slots holding a light after assignment
		Cnt_PointRebakes,       // slot cubes (re)baked this frame (6 faces each)
		Cnt_MovedStaticRedraws, // cached Near/Far maps redrawn in place because a static moved
		// Strip stitching (DrawGeoArrays):
		Cnt_StitchedDraws,      // multi-strip meshes drawn in one call
		Cnt_StitchedStrips,     // strips those draws covered (the per-strip calls they replaced)
		Cnt_StitchBuilds,       // stitched index buffers built this frame
		Cnt_StitchFallbacks,    // multi-strip meshes still drawn strip by strip (unstitchable or over budget)
		// Cube-face instancing (DrawCubeFace):
		Cnt_CubeInstancedDraws, // instanced draws, summed over faces
		Cnt_CubeInstancedItems, // mesh copies those draws covered (the Render() calls they replaced)
		// Actor overlay camera-side cull (CollectCellGeo):
		Cnt_OverlayRefsKept,    // overlay refs whose shadow can reach the view or the player
		Cnt_OverlayRefsCulled,  // overlay refs dropped because it cannot
		// Carried-light cube camera-side cull (CullCubeCastersToView):
		Cnt_CubeCastersKept,    // cube list entries whose shadow can reach the view
		Cnt_CubeCastersCulled,  // cube list entries dropped because it cannot
		// Actor-overlay piece sizes, before the [ExteriorsSkin] MinRadius cut (cumulative):
		Cnt_SkinRadius2,        // pieces with bound radius under 2 units
		Cnt_SkinRadius4,        // ...under 4
		Cnt_SkinRadius8,        // ...under 8
		Cnt_SkinRadius16,       // ...under 16
		Cnt_SkinSmallSkipped,   // pieces the MinRadius cut dropped
		Cnt_COUNT
	};
	const char* const ShadowCounterNames[Cnt_COUNT] = {
		"DrawCalls", "DrawCalls:Cube", "DrawCalls:CubeActor", "RenderCalls:Cube", "CubeActorGeo",
		"InstancedDraws", "CubeLightsDrawn", "CubeLightsCached",
		"Dir:TerrainDraws", "Dir:ItemsInstanced", "Dir:ItemsImmNonInst", "Dir:ItemsImmAlpha",
		"Dir:Groups", "Dir:InstancedItems", "Dir:FallbackItems",
		"Point:Candidates", "Point:SlotsActive", "Point:Rebakes", "Dir:MovedRedraws",
		"Stitch:Draws", "Stitch:Strips", "Stitch:Builds", "Stitch:Fallbacks",
		"Cube:InstDraws", "Cube:InstItems",
		"Skin:RefsKept", "Skin:RefsCulled",
		"Cube:CastersKept", "Cube:CastersCulled",
		"Skin:Radius<2", "Skin:Radius<4", "Skin:Radius<8", "Skin:Radius<16", "Skin:SmallSkipped"
	};
	// When true, draw/Render counters attribute to the cube/point-light path (set around its submission).
	bool gCubeBucket = false;
	bool gCubeActorBucket = false; // narrower: the actor sub-path within the cube path
	bool gTerrainBucket = false;   // directional terrain submission (for Cnt_DirTerrainDraws)

	struct PhaseAccum { double Ms; UInt32 Calls; };
	PhaseAccum gPhase[Phase_COUNT] = {};
	UInt32     gCounter[Cnt_COUNT] = {};
	LONGLONG   gQpcFreq = 0;
	int        gFrames = 0;
	const int  ReportFrames = 600;
	bool       ProfilingEnabled = false;

	inline LONGLONG QpcNow() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
	inline void ProfileCount(ShadowCounter c, UInt32 n = 1) { if (ProfilingEnabled) gCounter[c] += n; }

	struct ScopeTimer {
		ShadowPhase Phase;
		LONGLONG    Start;
		ScopeTimer(ShadowPhase p) : Phase(p), Start(ProfilingEnabled ? QpcNow() : 0) {}
		~ScopeTimer() {
			if (!ProfilingEnabled) return;
			gPhase[Phase].Ms += (double)(QpcNow() - Start) * 1000.0 / (double)gQpcFreq;
			gPhase[Phase].Calls++;
		}
	};

	// Split timing for a sequence of stages: each call charges the time since Last to Phase and returns
	// the new boundary, one QPC per stage instead of two. Free when profiling is off.
	inline LONGLONG ProfileStamp() { return ProfilingEnabled ? QpcNow() : 0; }
	inline LONGLONG ProfileSplit(ShadowPhase Phase, LONGLONG Last) {
		if (!ProfilingEnabled) return 0;
		LONGLONG Now = QpcNow();
		gPhase[Phase].Ms += (double)(Now - Last) * 1000.0 / (double)gQpcFreq;
		gPhase[Phase].Calls++;
		return Now;
	}

	void ShadowProfileFrameBegin() {
		ProfilingEnabled = TheSettingManager->SettingsMain.Develop.ProfileShadows != 0;
		if (ProfilingEnabled && gQpcFreq == 0) {
			LARGE_INTEGER f; QueryPerformanceFrequency(&f); gQpcFreq = f.QuadPart;
		}
	}

	void ShadowProfileFrameEnd() {
		if (!ProfilingEnabled || ++gFrames < ReportFrames) return;
		Logger::Log("[ShadowProfile] avg over %d frames  (ms/frame | ms/call | calls/frame)", gFrames);
		for (int i = 0; i < Phase_COUNT; i++) {
			double msFrame  = gPhase[i].Ms / gFrames;
			double msCall   = gPhase[i].Calls ? gPhase[i].Ms / gPhase[i].Calls : 0.0;
			double callRate = (double)gPhase[i].Calls / gFrames;
			Logger::Log("[ShadowProfile]   %-14s %8.4f | %8.4f | %6.2f", ShadowPhaseNames[i], msFrame, msCall, callRate);
			gPhase[i].Ms = 0.0; gPhase[i].Calls = 0;
		}
		Logger::Log("[ShadowProfile] counts (per frame):");
		for (int i = 0; i < Cnt_COUNT; i++) {
			Logger::Log("[ShadowProfile]   %-16s %9.2f", ShadowCounterNames[i], (double)gCounter[i] / gFrames);
			gCounter[i] = 0;
		}
		gFrames = 0;
	}
}

// Publish the deferred shadow bias constants. Two things are going on here:
//
// 1. Under AdaptiveBias all four values are authored in shadow-map TEXELS, so each cascade's own
//    texel size applies -- near's texels are 4x finer than far's, so one world-unit depth bias would
//    over-bias near and leak light at contacts. The normal offsets (.x/.y) become world units
//    (texels * 2R/Size); the depth biases (.z/.w) become normalized ortho depth (world / 2*FarPlane,
//    the span the projection covers), which is what the shader compares against. The legacy path
//    wants the raw numbers, so all scaling is skipped when AdaptiveBias is off.
// 2. Bias is NOT weather-dependent, so the values come from the canonical Exteriors struct while only
//    the cascade geometry comes from the weather-selected one (SelectExteriorShadowSettings returns
//    ExteriorsAlt/ExteriorsPrecip, copies the menu re-syncs after every sun-shadow edit).
void ShadowManager::PublishShadowBiasConstants(SettingsShadowStruct::ExteriorsStruct* Selected) {
	auto& Ext = TheSettingManager->SettingsShadows.Exteriors;
	auto& Sm = TheShaderManager->ShaderConst.ShadowMap;

	float ScaleNear = 1.0f;
	float ScaleFar = 1.0f;
	float ScaleSkin = 1.0f;
	float WorldToOrthoDepth = 1.0f;
	if (Ext.AdaptiveBias) {
		if (Selected->ShadowMapSize[MapNear])
			ScaleNear = (2.0f * Selected->ShadowMapRadius[MapNear]) / (float)Selected->ShadowMapSize[MapNear];
		if (Selected->ShadowMapSize[MapFar])
			ScaleFar = (2.0f * Selected->ShadowMapRadius[MapFar]) / (float)Selected->ShadowMapSize[MapFar];
		// The skin map is allocated at the near size (CreateShadowMapSurfaces), over its own radius.
		if (Selected->ShadowMapSize[MapNear])
			ScaleSkin = (2.0f * Selected->ShadowMapRadius[MapSkin]) / (float)Selected->ShadowMapSize[MapNear];
		// Selected, not canonical: the bake built its projection from it.
		if (Selected->ShadowMapFarPlane > 0.0f)
			WorldToOrthoDepth = 1.0f / (2.0f * Selected->ShadowMapFarPlane);
	}

	Sm.ShadowBiasDeferred.x = Ext.deferredNormBias * ScaleNear;
	Sm.ShadowBiasDeferred.y = Ext.deferredFarNormBias * ScaleFar;
	Sm.ShadowBiasDeferred.z = Ext.deferredConstBias * ScaleNear * WorldToOrthoDepth;
	Sm.ShadowBiasDeferred.w = Ext.deferredFarConstBias * ScaleFar * WorldToOrthoDepth;
	Sm.ShadowBiasSkin.x = Ext.deferredSkinConstBias * ScaleSkin * WorldToOrthoDepth;
	Sm.ShadowBiasSkin.y = Ext.deferredSkinGroundBias * ScaleSkin * WorldToOrthoDepth;
	Sm.ShadowBiasSkin.z = Ext.deferredSkinTerminatorWidth;

	Sm.ShadowBiasAdaptive.x = Ext.BiasTerminatorWidth;
	Sm.ShadowBiasAdaptive.y = Ext.BiasMaxSlope;
	Sm.ShadowBiasAdaptive.z = Ext.AdaptiveBias ? 1.0f : 0.0f;
	// .w (sun-active) belongs to RenderExteriorShadows, which also runs on sunless
	// frames; this only runs with sun, so it could never clear it.
}

// Startup publish. Uses the canonical Exteriors struct rather than SelectExteriorShadowSettings(),
// which depends on weather state that is not available this early.
void ShadowManager::InitShadowBiasConstants() {
	PublishShadowBiasConstants(&TheSettingManager->SettingsShadows.Exteriors);
}

void ShadowManager::LoadShadowShaders(IDirect3DDevice9* Device) {
	ShadowMapVertex = new ShaderRecord();
	if (ShadowMapVertex->LoadShader("ShadowMap.vso")) Device->CreateVertexShader((const DWORD*)ShadowMapVertex->Function, &ShadowMapVertexShader);
	ShadowMapPixel = new ShaderRecord();
	if (ShadowMapPixel->LoadShader("ShadowMap.pso")) Device->CreatePixelShader((const DWORD*)ShadowMapPixel->Function, &ShadowMapPixelShader);
	ShadowCubeMapVertex = new ShaderRecord();
	if (ShadowCubeMapVertex->LoadShader("ShadowCubeMap.vso")) Device->CreateVertexShader((const DWORD*)ShadowCubeMapVertex->Function, &ShadowCubeMapVertexShader);
	ShadowCubeMapPixel = new ShaderRecord();
	if (ShadowCubeMapPixel->LoadShader("ShadowCubeMap.pso")) Device->CreatePixelShader((const DWORD*)ShadowCubeMapPixel->Function, &ShadowCubeMapPixelShader);
	// Optional instanced static shadow VS; if uncompiled the handle stays NULL
	// and rendering falls back to the per-object path.
	ShadowMapInstancedVertex = new ShaderRecord();
	if (ShadowMapInstancedVertex->LoadShader("ShadowMapInstanced.vso")) Device->CreateVertexShader((const DWORD*)ShadowMapInstancedVertex->Function, &ShadowMapInstancedVertexShader);
	// Optional too: without it the dynamic-tree composites draw one tree at a time.
	ShadowMapTreeInstancedVertex = new ShaderRecord();
	if (ShadowMapTreeInstancedVertex->LoadShader("ShadowMapTreeInstanced.vso")) Device->CreateVertexShader((const DWORD*)ShadowMapTreeInstancedVertex->Function, &ShadowMapTreeInstancedVertexShader);
	// Optional too: without it cube faces draw one mesh copy at a time.
	ShadowCubeMapInstancedVertex = new ShaderRecord();
	if (ShadowCubeMapInstancedVertex->LoadShader("ShadowCubeMapInstanced.vso")) Device->CreateVertexShader((const DWORD*)ShadowCubeMapInstancedVertex->Function, &ShadowCubeMapInstancedVertexShader);
}

// Whether the device can MIN-blend into an R32F render target, which CompositeDynamicTrees needs.
static bool SupportsR32FMinBlend(IDirect3DDevice9* Device) {
	D3DCAPS9 Caps;
	if (FAILED(Device->GetDeviceCaps(&Caps)) || !(Caps.PrimitiveMiscCaps & D3DPMISCCAPS_BLENDOP)) return false;
	IDirect3D9* D3D = NULL;
	if (FAILED(Device->GetDirect3D(&D3D)) || !D3D) return false;
	D3DDEVICE_CREATION_PARAMETERS Params;
	D3DDISPLAYMODE Mode;
	bool Ok = SUCCEEDED(Device->GetCreationParameters(&Params))
		&& SUCCEEDED(D3D->GetAdapterDisplayMode(Params.AdapterOrdinal, &Mode))
		&& SUCCEEDED(D3D->CheckDeviceFormat(Params.AdapterOrdinal, Params.DeviceType, Mode.Format,
			D3DUSAGE_RENDERTARGET | D3DUSAGE_QUERY_POSTPIXELSHADER_BLENDING, D3DRTYPE_TEXTURE, D3DFMT_R32F));
	D3D->Release();
	return Ok;
}

void ShadowManager::CreateShadowMapSurfaces(IDirect3DDevice9* Device, SettingsShadowStruct::ExteriorsStruct* ShadowsExteriors) {
	// Zero all four map slots, then allocate MapOrtho (precipitation occlusion)
	// here and the sun maps below. R32F colour + D24S8 depth throughout.
	for (int i = 0; i < 4; i++) {
		ShadowMapTexture[i] = NULL;
		ShadowMapSurface[i] = NULL;
		ShadowMapDepthSurface[i] = NULL;
		ShadowMapViewPort[i] = { 0, 0, 0, 0, 0.0f, 1.0f };
	}
	int Ortho = ShadowMapTypeEnum::MapOrtho;
	UINT ShadowMapSize = ShadowsExteriors->ShadowMapSize[Ortho];
	Device->CreateTexture(ShadowMapSize, ShadowMapSize, 1, D3DUSAGE_RENDERTARGET, D3DFMT_R32F, D3DPOOL_DEFAULT, &ShadowMapTexture[Ortho], NULL);
	ShadowMapTexture[Ortho]->GetSurfaceLevel(0, &ShadowMapSurface[Ortho]);
	Device->CreateDepthStencilSurface(ShadowMapSize, ShadowMapSize, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, true, &ShadowMapDepthSurface[Ortho], NULL);
	ShadowMapViewPort[Ortho] = { 0, 0, ShadowMapSize, ShadowMapSize, 0.0f, 1.0f };

	// Sun maps: Near = crisp small radius, Far = wide coarse, Skin = per-frame
	// actor overlay against the near region's baked projection.
	for (int m = ShadowMapTypeEnum::MapNear; m <= ShadowMapTypeEnum::MapSkin; m++) {
		if (m == ShadowMapTypeEnum::MapOrtho) continue;
		// Skin is allocated at the near resolution: the apply reuses the near texel
		// size for its PCF kernel, whatever [ExteriorsSkin] ShadowMapSize says.
		UINT Size = ShadowsExteriors->ShadowMapSize[m == ShadowMapTypeEnum::MapSkin ? ShadowMapTypeEnum::MapNear : m];
		if (!Size) continue;
		Device->CreateTexture(Size, Size, 1, D3DUSAGE_RENDERTARGET, D3DFMT_R32F, D3DPOOL_DEFAULT, &ShadowMapTexture[m], NULL);
		ShadowMapTexture[m]->GetSurfaceLevel(0, &ShadowMapSurface[m]);
		Device->CreateDepthStencilSurface(Size, Size, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, true, &ShadowMapDepthSurface[m], NULL);
		ShadowMapViewPort[m] = { 0, 0, Size, Size, 0.0f, 1.0f };
	}

	// Previous-bake copies for the static crossfade, allocated here because
	// EffectRecord::LoadTexture resolves sampler textures once at effect load.
	// Skipped when fading is off, saving ~32 MB.
	ShadowMapTexturePrev[0] = ShadowMapTexturePrev[1] = NULL;
	ShadowMapSurfacePrev[0] = ShadowMapSurfacePrev[1] = NULL;
	StaticFadeReady = false;
	// Not with CacheStaticShadows = 0: every-frame rebakes never pop, and the
	// fade's rebake gate would silently re-enable caching.
	if (ShadowsExteriors->FadeTime > 0.0f && ShadowsExteriors->CacheStaticShadows) {
		bool Ok = true;
		for (int m = ShadowMapTypeEnum::MapNear; m <= ShadowMapTypeEnum::MapFar; m++) {
			int r = m - ShadowMapTypeEnum::MapNear;
			UINT Size = ShadowsExteriors->ShadowMapSize[m];
			if (!Size) { Ok = false; break; }
			if (FAILED(Device->CreateTexture(Size, Size, 1, D3DUSAGE_RENDERTARGET, D3DFMT_R32F, D3DPOOL_DEFAULT, &ShadowMapTexturePrev[r], NULL))) { Ok = false; break; }
			if (FAILED(ShadowMapTexturePrev[r]->GetSurfaceLevel(0, &ShadowMapSurfacePrev[r]))) { Ok = false; break; }
		}
		if (!Ok) {
			// Release a partial allocation, so TextureManager can never bind a texture
			// the disabled feature believes does not exist.
			for (int r = 0; r < 2; r++) {
				if (ShadowMapSurfacePrev[r]) { ShadowMapSurfacePrev[r]->Release(); ShadowMapSurfacePrev[r] = NULL; }
				if (ShadowMapTexturePrev[r]) { ShadowMapTexturePrev[r]->Release(); ShadowMapTexturePrev[r] = NULL; }
			}
		}
		StaticFadeReady = Ok;
		Logger::Log("[ShadowFade] previous-bake copies %s (FadeTime %.2fs)", Ok ? "allocated" : "FAILED - fading disabled", ShadowsExteriors->FadeTime);
	}

	// Static-only bakes for DynamicTrees, which composites trees over them with MIN blending.
	StaticMapTexture[0] = StaticMapTexture[1] = NULL;
	StaticMapSurface[0] = StaticMapSurface[1] = NULL;
	if (ShadowsExteriors->DynamicTrees) {
		bool CanBlend = SupportsR32FMinBlend(Device);
		for (int r = 0; r < 2 && CanBlend; r++) {
			if (r == 1 && !ShadowsExteriors->DynamicTreesFar) continue;
			UINT Size = ShadowsExteriors->ShadowMapSize[MapNear + r];
			if (!Size) continue;
			if (FAILED(Device->CreateTexture(Size, Size, 1, D3DUSAGE_RENDERTARGET, D3DFMT_R32F, D3DPOOL_DEFAULT, &StaticMapTexture[r], NULL)) ||
				FAILED(StaticMapTexture[r]->GetSurfaceLevel(0, &StaticMapSurface[r]))) {
				if (StaticMapTexture[r]) { StaticMapTexture[r]->Release(); StaticMapTexture[r] = NULL; }
				StaticMapSurface[r] = NULL;
			}
		}
		Logger::Log("[DynamicTrees] near %s, far %s", StaticMapSurface[0] ? "on" : "off", StaticMapSurface[1] ? "on" : "off");
		if (!CanBlend) Logger::Log("[DynamicTrees] the device cannot blend R32F render targets; trees stay baked");
	}
}

void ShadowManager::CreateCubeMapSurfaces(IDirect3DDevice9* Device, UINT CubeMapSize) {
	// One R32F cube per point-light slot. Faces render one at a time with a depth
	// clear, so one depth-stencil surface serves every face of every cube.
	for (int i = 0; i < PointLightMax; i++) {
		ShadowCubeMapTexture[i] = NULL;
		for (int j = 0; j < 6; j++) ShadowCubeMapSurface[i][j] = NULL;
	}
	ShadowCubeMapDepthSurface = NULL;
	if (!TheSettingManager->SettingsShadows.Point.Enabled || !CubeMapSize) return;
	for (int i = 0; i < PointLightMax; i++) {
		if (FAILED(Device->CreateCubeTexture(CubeMapSize, 1, D3DUSAGE_RENDERTARGET, D3DFMT_R32F, D3DPOOL_DEFAULT, &ShadowCubeMapTexture[i], NULL))) {
			Logger::Log("ShadowManager: point cube map %d allocation FAILED (size %u)", i, CubeMapSize);
			ShadowCubeMapTexture[i] = NULL;
			break; // SelectPointLights uses only the slots before the first missing cube
		}
		for (int j = 0; j < 6; j++)
			ShadowCubeMapTexture[i]->GetCubeMapSurface((D3DCUBEMAP_FACES)j, 0, &ShadowCubeMapSurface[i][j]);
	}
	if (FAILED(Device->CreateDepthStencilSurface(CubeMapSize, CubeMapSize, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, true, &ShadowCubeMapDepthSurface, NULL))) {
		Logger::Log("ShadowManager: point cube depth surface allocation FAILED (size %u)", CubeMapSize);
		ShadowCubeMapDepthSurface = NULL;
	}
}

ShadowManager::ShadowManager() {
	Logger::Log("Starting the shadows manager...");
	TheShadowManager = this;

	IDirect3DDevice9* Device = TheRenderManager->device;
	SettingsShadowStruct::ExteriorsStruct* ShadowsExteriors = &TheSettingManager->SettingsShadows.Exteriors;

	InitShadowBiasConstants();

	// ShaderConst is never zeroed and Data.y (darkness) is only written on sun
	// frames, yet the apply and several std::clamp lower bounds read it first.
	// 1.0 = no darkening.
	TheShaderManager->ShaderConst.Shadow.Data.y = 1.0f;

	// PublishShadowBiasConstants never writes the sun-active flag, so seed it
	// too; 0 = terminator ramp off.
	TheShaderManager->ShaderConst.ShadowMap.ShadowBiasAdaptive.w = 0.0f;

	UINT ShadowCubeMapSize = TheSettingManager->SettingsShadows.Point.ShadowCubeMapSize;

	CurrentCell = NULL;
	PointCurrentCell = NULL;
	PointSlotsActive = 0;
	PointSlotsShaded = 0;
	EnableStaticMaps = false;
	EnableStaticMapsFrameCount = 0;
	ShadowMapInstancedVertexShader = NULL;
	ShadowMapTreeInstancedVertexShader = NULL;
	TreeInstanceGroupCount = 0;
	ShadowCubeMapInstancedVertex = NULL;
	ShadowCubeMapInstancedVertexShader = NULL;
	CubeGroupCount = 0;
	StitchFrame = 0;
	StitchBuildsLeft = 0;
	InstanceVB = NULL;
	InstanceVBCapacity = 0;
	InstanceGroupCount = 0;
	ShadowGeoCount = 0;
	CollectWorldSpace = false;
	CollectSkinnedOnly = false;
	OverlayViewCull = false;
	OverlayKeepRadius = 0.0f;
	CollectTreesOnly = false;
	TreeWindPass = false;
	TreesDynamic[0] = TreesDynamic[1] = false;
	TreeCompositeDirty[0] = TreeCompositeDirty[1] = true;
	FarTreeFramesSinceComposite = 0;
	CollectAnchor = D3DXVECTOR3(0.0f, 0.0f, 0.0f);

	StaticFadeT = 1.0f;
	StaticFadeLastMs = 0.0;
	ForceRebake = false;
	// Seeded to MapFar so the steady-state picker gives MapNear the first bake.
	LastBakedRegion = MapFar;
	// Seeded like Shadow.Data.y: 1.0 is the neutral "no crossfade" value the
	// apply must see before the first sun frame.
	TheShaderManager->ShaderConst.ShadowMap.ShadowFadeData = D3DXVECTOR4(1.0f, 0.0f, 0.0f, 0.0f);
	// The whole map, so the apply never skips the actor kernel before the first overlay publishes.
	TheShaderManager->ShaderConst.ShadowMap.ShadowSkinBounds = D3DXVECTOR4(0.0f, 0.0f, 1.0f, 1.0f);

	for (int i = 0; i < 2; i++) {
		Regions[i].Valid = false; D3DXMatrixIdentity(&Regions[i].BakedViewProj); Regions[i].AnchorPos = D3DXVECTOR3(0.0f, 0.0f, 0.0f); Regions[i].BakedSunDir = D3DXVECTOR4(0.0f, 0.0f, 0.0f, 0.0f);
		D3DXMatrixIdentity(&Regions[i].PrevBakedViewProj); Regions[i].PrevAnchorPos = D3DXVECTOR3(0.0f, 0.0f, 0.0f); Regions[i].PrevValid = false;
		Regions[i].Fingerprint = 0; Regions[i].FingerprintStale = true;
	}

	LoadShadowShaders(Device);
	CreateShadowMapSurfaces(Device, ShadowsExteriors);
	CreateCubeMapSurfaces(Device, ShadowCubeMapSize);
	FarTerrainShadow::Create(Device);
	ValleyMist::Create(Device);

	ShadowCubeMapViewPort = { 0, 0, ShadowCubeMapSize, ShadowCubeMapSize, 0.0f, 1.0f };
	for (int i = 0; i < PointLightMax; i++) {
		PointSlots[i].Light = NULL;
		PointSlots[i].BakedLightPos = D3DXVECTOR3(0.0f, 0.0f, 0.0f);
		PointSlots[i].BakedFarPlane = 0.0f;
		PointSlots[i].Checksum = 0;
		PointSlots[i].Valid = false;
		PointSlots[i].ViewCulled = false;
		PointSlots[i].Intensity = 0.0f;
		PointSlots[i].LastFarPlane = 0.0f;
		PointSlots[i].LastRadius = 0.0f;
		PointSlots[i].LastLuminance = 0.0f;
		PointSlots[i].RetiringLight = NULL;
		PointSlots[i].ShadedLight = NULL;
	}
	PointFadeLastMs = 0.0;

	ResetIntervals();
}

void ShadowManager::CreateD3DMatrix(D3DMATRIX* Matrix, NiTransform* Transform) {

	NiMatrix33* Rot = &Transform->rot;
	NiPoint3* Pos = &Transform->pos;
	float Scale = Transform->scale;

	Matrix->_11 = Rot->data[0][0] * Scale;
	Matrix->_12 = Rot->data[1][0] * Scale;
	Matrix->_13 = Rot->data[2][0] * Scale;
	Matrix->_14 = 0.0f;
	Matrix->_21 = Rot->data[0][1] * Scale;
	Matrix->_22 = Rot->data[1][1] * Scale;
	Matrix->_23 = Rot->data[2][1] * Scale;
	Matrix->_24 = 0.0f;
	Matrix->_31 = Rot->data[0][2] * Scale;
	Matrix->_32 = Rot->data[1][2] * Scale;
	Matrix->_33 = Rot->data[2][2] * Scale;
	Matrix->_34 = 0.0f;
	Matrix->_41 = Pos->x - TheRenderManager->CameraPosition.x;
	Matrix->_42 = Pos->y - TheRenderManager->CameraPosition.y;
	Matrix->_43 = Pos->z - TheRenderManager->CameraPosition.z;
	Matrix->_44 = 1.0f;

}

// World-space variant of CreateD3DMatrix (no camera subtraction) for cached bakes rendered against a
// world-anchored ShadowViewProj.
void ShadowManager::CreateD3DMatrixWorld(D3DMATRIX* Matrix, NiTransform* Transform) {
	NiMatrix33* Rot = &Transform->rot;
	NiPoint3* Pos = &Transform->pos;
	float Scale = Transform->scale;
	Matrix->_11 = Rot->data[0][0] * Scale; Matrix->_12 = Rot->data[1][0] * Scale; Matrix->_13 = Rot->data[2][0] * Scale; Matrix->_14 = 0.0f;
	Matrix->_21 = Rot->data[0][1] * Scale; Matrix->_22 = Rot->data[1][1] * Scale; Matrix->_23 = Rot->data[2][1] * Scale; Matrix->_24 = 0.0f;
	Matrix->_31 = Rot->data[0][2] * Scale; Matrix->_32 = Rot->data[1][2] * Scale; Matrix->_33 = Rot->data[2][2] * Scale; Matrix->_34 = 0.0f;
	// Anchor-relative translation keeps cached-bake geometry near the origin.
	Matrix->_41 = Pos->x - CollectAnchor.x; Matrix->_42 = Pos->y - CollectAnchor.y; Matrix->_43 = Pos->z - CollectAnchor.z; Matrix->_44 = 1.0f;
}

void ShadowManager::GetShadowFrustum(ShadowMapTypeEnum ShadowMapType, D3DMATRIX* Matrix) {

	ShadowMapFrustum[ShadowMapType][PlaneNear].a = Matrix->_13;
	ShadowMapFrustum[ShadowMapType][PlaneNear].b = Matrix->_23;
	ShadowMapFrustum[ShadowMapType][PlaneNear].c = Matrix->_33;
	ShadowMapFrustum[ShadowMapType][PlaneNear].d = Matrix->_43;
	ShadowMapFrustum[ShadowMapType][PlaneFar].a = Matrix->_14 - Matrix->_13;
	ShadowMapFrustum[ShadowMapType][PlaneFar].b = Matrix->_24 - Matrix->_23;
	ShadowMapFrustum[ShadowMapType][PlaneFar].c = Matrix->_34 - Matrix->_33;
	ShadowMapFrustum[ShadowMapType][PlaneFar].d = Matrix->_44 - Matrix->_43;
	ShadowMapFrustum[ShadowMapType][PlaneLeft].a = Matrix->_14 + Matrix->_11;
	ShadowMapFrustum[ShadowMapType][PlaneLeft].b = Matrix->_24 + Matrix->_21;
	ShadowMapFrustum[ShadowMapType][PlaneLeft].c = Matrix->_34 + Matrix->_31;
	ShadowMapFrustum[ShadowMapType][PlaneLeft].d = Matrix->_44 + Matrix->_41;
	ShadowMapFrustum[ShadowMapType][PlaneRight].a = Matrix->_14 - Matrix->_11;
	ShadowMapFrustum[ShadowMapType][PlaneRight].b = Matrix->_24 - Matrix->_21;
	ShadowMapFrustum[ShadowMapType][PlaneRight].c = Matrix->_34 - Matrix->_31;
	ShadowMapFrustum[ShadowMapType][PlaneRight].d = Matrix->_44 - Matrix->_41;
	ShadowMapFrustum[ShadowMapType][PlaneTop].a = Matrix->_14 - Matrix->_12;
	ShadowMapFrustum[ShadowMapType][PlaneTop].b = Matrix->_24 - Matrix->_22;
	ShadowMapFrustum[ShadowMapType][PlaneTop].c = Matrix->_34 - Matrix->_32;
	ShadowMapFrustum[ShadowMapType][PlaneTop].d = Matrix->_44 - Matrix->_42;
	ShadowMapFrustum[ShadowMapType][PlaneBottom].a = Matrix->_14 + Matrix->_12;
	ShadowMapFrustum[ShadowMapType][PlaneBottom].b = Matrix->_24 + Matrix->_22;
	ShadowMapFrustum[ShadowMapType][PlaneBottom].c = Matrix->_34 + Matrix->_32;
	ShadowMapFrustum[ShadowMapType][PlaneBottom].d = Matrix->_44 + Matrix->_42;
	for (int i = 0; i < 6; ++i) {
		D3DXPLANE Plane(ShadowMapFrustum[ShadowMapType][i]);
		D3DXPlaneNormalize(&ShadowMapFrustum[ShadowMapType][i], &Plane);
	}

}

void ShadowManager::GetFrustumPlanes(D3DXPLANE* Frustum, D3DXMATRIX* Matrix) {

	Frustum[PlaneNear].a   = Matrix->_13;
	Frustum[PlaneNear].b   = Matrix->_23;
	Frustum[PlaneNear].c   = Matrix->_33;
	Frustum[PlaneNear].d   = Matrix->_43;
	Frustum[PlaneFar].a    = Matrix->_14 - Matrix->_13;
	Frustum[PlaneFar].b    = Matrix->_24 - Matrix->_23;
	Frustum[PlaneFar].c    = Matrix->_34 - Matrix->_33;
	Frustum[PlaneFar].d    = Matrix->_44 - Matrix->_43;
	Frustum[PlaneLeft].a   = Matrix->_14 + Matrix->_11;
	Frustum[PlaneLeft].b   = Matrix->_24 + Matrix->_21;
	Frustum[PlaneLeft].c   = Matrix->_34 + Matrix->_31;
	Frustum[PlaneLeft].d   = Matrix->_44 + Matrix->_41;
	Frustum[PlaneRight].a  = Matrix->_14 - Matrix->_11;
	Frustum[PlaneRight].b  = Matrix->_24 - Matrix->_21;
	Frustum[PlaneRight].c  = Matrix->_34 - Matrix->_31;
	Frustum[PlaneRight].d  = Matrix->_44 - Matrix->_41;
	Frustum[PlaneTop].a    = Matrix->_14 - Matrix->_12;
	Frustum[PlaneTop].b    = Matrix->_24 - Matrix->_22;
	Frustum[PlaneTop].c    = Matrix->_34 - Matrix->_32;
	Frustum[PlaneTop].d    = Matrix->_44 - Matrix->_42;
	Frustum[PlaneBottom].a = Matrix->_14 + Matrix->_12;
	Frustum[PlaneBottom].b = Matrix->_24 + Matrix->_22;
	Frustum[PlaneBottom].c = Matrix->_34 + Matrix->_32;
	Frustum[PlaneBottom].d = Matrix->_44 + Matrix->_42;
	for (int i = 0; i < 6; ++i) {
		D3DXPLANE Plane(Frustum[i]);
		D3DXPlaneNormalize(&Frustum[i], &Plane);
	}

}

bool ShadowManager::InFrustum(D3DXPLANE* Frustum, NiGeometry* Geo) {

	NiBound* Bound = Geo->GetWorldBound();
	if (!Bound) return true; // Cannot cull without a bound; keep it.

	D3DXVECTOR3 Position = { Bound->Center.x - TheRenderManager->CameraPosition.x, Bound->Center.y - TheRenderManager->CameraPosition.y, Bound->Center.z - TheRenderManager->CameraPosition.z };
	for (int i = 0; i < 6; ++i) {
		if (D3DXPlaneDotCoord(&Frustum[i], &Position) <= -Bound->Radius) return false;
	}
	return true;

}

// True if the form type can ever cast shadows (independent of the per-map-type Forms filter).
static bool IsShadowCastableType(UInt8 TypeID) {
	switch (TypeID) {
	case TESForm::FormType::kFormType_Activator:
	case TESForm::FormType::kFormType_Apparatus:
	case TESForm::FormType::kFormType_Book:
	case TESForm::FormType::kFormType_Container:
	case TESForm::FormType::kFormType_Door:
	case TESForm::FormType::kFormType_Misc:
	case TESForm::FormType::kFormType_Stat:
	case TESForm::FormType::kFormType_Tree:
	case TESForm::FormType::kFormType_Furniture:
		return true;
	default:
		return TypeID >= TESForm::FormType::kFormType_NPC && TypeID <= TESForm::FormType::kFormType_LeveledCreature;
	}
}

static bool IsActorFormType(UInt8 TypeID) {
	return TypeID >= TESForm::FormType::kFormType_NPC && TypeID <= TESForm::FormType::kFormType_LeveledCreature;
}

// Folds Value into a running hash (splitmix64 finalizer), for the order-independent pose sums.
static inline UInt64 MixHash(UInt64 Hash, UInt64 Value) {
	UInt64 z = Hash * 0x9E3779B97F4A7C15ull + Value + 0x632BE59BD9B4E019ull;
	z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
	z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
	return z ^ (z >> 31);
}

// Identity and pose of a ref's root node: the node itself, world position to whole units, rotation to
// ~0.1 degree, scale, and the AppCulled bit (Disable). Quantized so float noise on a resting object
// never reads as movement. Summing these per ref makes a cache key that changes when any caster
// moves, rotates, rescales, is disabled, or enters or leaves the set.
static UInt64 RefPoseHash(NiNode* Node) {
	const NiTransform& T = Node->m_worldTransform;
	UInt64 Hash = MixHash(0, (UInt64)(uintptr_t)Node);
	Hash = MixHash(Hash, (UInt32)(SInt32)floorf(T.pos.x));
	Hash = MixHash(Hash, (UInt32)(SInt32)floorf(T.pos.y));
	Hash = MixHash(Hash, (UInt32)(SInt32)floorf(T.pos.z));
	for (int i = 0; i < 3; i++)
		for (int j = 0; j < 3; j++)
			Hash = MixHash(Hash, (UInt32)lrintf(T.rot.data[i][j] * 512.0f));
	Hash = MixHash(Hash, (UInt32)lrintf(T.scale * 1024.0f));
	return MixHash(Hash, (Node->m_flags & NiAVObject::kFlag_AppCulled) ? 1 : 0);
}

// Whether the given Forms filter enables shadows for this form type.
static bool FormsAllows(SettingsShadowStruct::FormsStruct* Forms, UInt8 TypeID) {
	switch (TypeID) {
	case TESForm::FormType::kFormType_Activator: return Forms->Activators;
	case TESForm::FormType::kFormType_Apparatus: return Forms->Apparatus;
	case TESForm::FormType::kFormType_Book:      return Forms->Books;
	case TESForm::FormType::kFormType_Container: return Forms->Containers;
	case TESForm::FormType::kFormType_Door:      return Forms->Doors;
	case TESForm::FormType::kFormType_Misc:      return Forms->Misc;
	case TESForm::FormType::kFormType_Stat:      return Forms->Statics;
	case TESForm::FormType::kFormType_Tree:      return Forms->Trees;
	case TESForm::FormType::kFormType_Furniture: return Forms->Furniture;
	default:
		return TypeID >= TESForm::FormType::kFormType_NPC && TypeID <= TESForm::FormType::kFormType_LeveledCreature && Forms->Actors;
	}
}

TESObjectREFR* ShadowManager::GetRef(TESObjectREFR* Ref, SettingsShadowStruct::FormsStruct* Forms, SettingsShadowStruct::ExcludedFormsList* ExcludedForms) {

	if (Ref && Ref->GetNode()) {
		TESForm* Form = Ref->baseForm;
		if (!(Ref->flags & TESForm::FormFlags::kFormFlags_NotCastShadows) && FormsAllows(Forms, Form->formType)) {
			if (!(ExcludedForms->size() > 0 && std::binary_search(ExcludedForms->begin(), ExcludedForms->end(), Form->refID)))
				return Ref;
		}
	}
	return NULL;

}


bool ShadowManager::InShadowFrustum(ShadowMapTypeEnum ShadowMapType, NiAVObject* Object) {

	NiBound* Bound = Object->GetWorldBound();
	if (!Bound) return false;

	// Cull in the frustum's own space: anchor-relative in cached bakes,
	// camera-relative otherwise, matching how Render() places terrain.
	float BaseX = CollectWorldSpace ? CollectAnchor.x : TheRenderManager->CameraPosition.x;
	float BaseY = CollectWorldSpace ? CollectAnchor.y : TheRenderManager->CameraPosition.y;
	float BaseZ = CollectWorldSpace ? CollectAnchor.z : TheRenderManager->CameraPosition.z;
	D3DXVECTOR3 Position = { Bound->Center.x - BaseX, Bound->Center.y - BaseY, Bound->Center.z - BaseZ };
	return SphereInShadowFrustum(ShadowMapType, Position, Bound->Radius);

}

// Plain 6-plane sphere test against one map's frustum. MapFar deliberately does NOT exclude what
// is inside the near cascade: the two cached maps re-anchor independently, so any region left out
// of a far bake goes stale once near moves, and receivers falling back to far lose their casters.
bool ShadowManager::SphereInShadowFrustum(ShadowMapTypeEnum ShadowMapType, const D3DXVECTOR3& Center, float Radius) {
	for (int i = 0; i < 6; ++i)
		if (D3DXPlaneDotCoord(&ShadowMapFrustum[ShadowMapType][i], &Center) <= -Radius) return false;
	return true;
}

// Flattens a ref's scene graph into renderable leaves for a cube bake. Both statics and actors go
// through this: a cube bake redraws everything it contains, so there is no reason to split them at
// draw time (the split exists only during classification, where actors use a wider radius).
// No water z-cull: submerged casters cast, matching the sun path (submerged-casters fix).
void ShadowManager::CollectCubeMapGeometry(NiAVObject* Object, std::vector<NiGeometry*>& Out) {

	if (Object && !(Object->m_flags & NiAVObject::kFlag_AppCulled)) {
		void* VFT = *(void**)Object;
		if (VFT == VFTNiNode || VFT == VFTBSFadeNode || VFT == VFTBSFaceGenNiNode || VFT == VFTBSTreeNode || VFT == VFTNiLODNode) {
			NiNode* Node = (NiNode*)Object;
			for (int i = 0; i < Node->m_children.end; i++) {
				CollectCubeMapGeometry(Node->m_children.data[i], Out);
			}
		}
		else if (VFT == VFTNiTriShape || VFT == VFTNiTriStrips) {
			NiGeometry* Geo = (NiGeometry*)Object;
			// Render() skips torches anyway; drop them once here, not per cube face.
			if (Geo->m_pcName && !memcmp(Geo->m_pcName, "Torch", 5)) return;
			// No SpeedTree leaves: the cube VS lacks their billboarding, and their path
			// writes c63, the cube VS's light position. Trunks still cast.
			if (Geo->m_parent && Geo->m_parent->m_pcName && !memcmp(Geo->m_parent->m_pcName, "Leaves", 6)) return;
			if (Geo->shader) {
				if (Geo->geomData->BuffData) {
					Out.emplace_back(Geo);
				}
				else if (Geo->skinInstance && Geo->skinInstance->SkinPartition && Geo->skinInstance->SkinPartition->Partitions) {
					if (Geo->skinInstance->SkinPartition->Partitions[0].BuffData) Out.emplace_back(Geo);
				}
			}
		}
	}

}

void ShadowManager::RenderTerrain(NiAVObject* Object, ShadowMapTypeEnum ShadowMapType, D3DXVECTOR4* ShadowData) {

	if (Object && !(Object->m_flags & NiAVObject::kFlag_AppCulled)) {
		void* VFT = *(void**)Object;
		if (VFT == VFTNiNode) {
			NiNode* Node = (NiNode*)Object;
			if (InShadowFrustum(ShadowMapType, Node)) {
				for (int i = 0; i < Node->m_children.end; i++) {
					RenderTerrain(Node->m_children.data[i], ShadowMapType, ShadowData);
				}
			}
		}
		else if (VFT == VFTNiTriShape || VFT == VFTNiTriStrips) {
			Render((NiGeometry*)Object, ShadowData);
		}
	}

}

void ShadowManager::Render(NiGeometry* Geo, D3DXVECTOR4* ShadowData, const D3DMATRIX* PrecomputedWorld) {

	NiGeometryData* ModelData = Geo->geomData;
	NiGeometryBufferData* GeoData = ModelData->BuffData;
	NiSkinInstance* SkinInstance = Geo->skinInstance;
	NiD3DShaderDeclaration* ShaderDeclaration = Geo->shader->ShaderDeclaration;

	if (Geo->m_pcName && !memcmp(Geo->m_pcName, "Torch", 5)) return;
	if (gCubeBucket) ProfileCount(Cnt_RenderCallsCube);

	ShadowData->x = 0.0f;
	ShadowData->y = 0.0f;
	if (GeoData) {
		// Reuse the per-light matrix for cube faces; otherwise build it now.
		if (PrecomputedWorld)
			TheShaderManager->ShaderConst.ShadowMap.ShadowWorld = *PrecomputedWorld;
		// Terrain has no precomputed matrix: place it anchor-relative in cached
		// bakes like the statics, or its shadow slides as the camera leaves the
		// anchor. Ortho stays camera-relative.
		else if (CollectWorldSpace)
			CreateD3DMatrixWorld(&TheShaderManager->ShaderConst.ShadowMap.ShadowWorld, &Geo->m_worldTransform);
		else
			CreateD3DMatrix(&TheShaderManager->ShaderConst.ShadowMap.ShadowWorld, &Geo->m_worldTransform);
		if (Geo->m_parent->m_pcName && !memcmp(Geo->m_parent->m_pcName, "Leaves", 6)) {
			SetupSpeedTreeLeafShader(Geo, ShadowData);
		} else {
			BSShaderProperty* LProp = (BSShaderProperty*)Geo->GetProperty(NiProperty::PropertyType::kType_Lighting);
			if (!LProp || !LProp->IsLightingProperty()) return;
			if (TreeWindPass && *(void**)LProp == VFTSpeedTreeBranchShaderProperty) SetupSpeedTreeBranchShader(Geo, ShadowData);
			if (AlphaEnabled) SetupAlphaTexture(Geo, LProp, ShadowData);
		}
		LONGLONG PackStart = ProfileStamp();
		TheRenderManager->PackGeometryBuffer(GeoData, ModelData, SkinInstance, ShaderDeclaration);
		ProfileSplit(Phase_RigidPack, PackStart);
		SetupGeoStreams(GeoData);
		CurrentVertex->SetCT();
		CurrentPixel->SetCT();
		DrawGeoArrays(GeoData, GeoData->PrimitiveType, GeoData->VertCount);
	} else {
		RenderSkinnedGeo(Geo, ShadowData);
	}

}


void ShadowManager::SetupShadowMapMatrices(ShadowMapTypeEnum ShadowMapType, SettingsShadowStruct::ExteriorsStruct* ShadowsExteriors, D3DXVECTOR3* At, D3DXVECTOR4* ShadowLightDir) {
	float FarPlane = ShadowsExteriors->ShadowMapFarPlane;
	float Radius = ShadowsExteriors->ShadowMapRadius[ShadowMapType];
	D3DXVECTOR3 Up(0.0f, 0.0f, 1.0f);
	D3DXMATRIX View, Proj;
	D3DXVECTOR3 Eye;
	Eye.x = At->x - FarPlane * ShadowLightDir->x * -1;
	Eye.y = At->y - FarPlane * ShadowLightDir->y * -1;
	Eye.z = At->z - FarPlane * ShadowLightDir->z * -1;
	D3DXMatrixLookAtRH(&View, &Eye, At, &Up);
	D3DXMatrixOrthoRH(&Proj, 2.0f * Radius, (1 + ShadowLightDir->z) * Radius, 0.0f, 2.0f * FarPlane);
	TheShaderManager->ShaderConst.ShadowMap.ShadowViewProj = View * Proj;
	TheShaderManager->ShaderConst.ShadowMap.ShadowCameraToLight[ShadowMapType] = TheRenderManager->InvViewProjMatrix * TheShaderManager->ShaderConst.ShadowMap.ShadowViewProj;
	BillboardRight = { View._11, View._21, View._31, 0.0f };
	BillboardUp    = { View._12, View._22, View._32, 0.0f };
	GetShadowFrustum(ShadowMapType, &TheShaderManager->ShaderConst.ShadowMap.ShadowViewProj);
}

void ShadowManager::SetupOrthoMapMatrices(SettingsShadowStruct::ExteriorsStruct* ShadowsExteriors, const D3DXVECTOR3& At, const D3DXVECTOR2& Shear) {
	float FarPlane = ShadowsExteriors->ShadowMapFarPlane;
	float Radius = ShadowsExteriors->ShadowMapRadius[MapOrtho];
	D3DXVECTOR3 Eye(At.x, At.y, At.z + FarPlane);
	D3DXVECTOR3 North(0.0f, 1.0f, 0.0f);
	D3DXMATRIX ShearAboutAt, View, Proj;
	D3DXMatrixIdentity(&ShearAboutAt);
	ShearAboutAt._31 = Shear.x;
	ShearAboutAt._32 = Shear.y;
	ShearAboutAt._41 = -Shear.x * At.z;
	ShearAboutAt._42 = -Shear.y * At.z;
	D3DXMatrixLookAtRH(&View, &Eye, &At, &North);
	D3DXMatrixOrthoRH(&Proj, 2.0f * Radius, 2.0f * Radius, 0.0f, 2.0f * FarPlane);
	TheShaderManager->ShaderConst.ShadowMap.ShadowViewProj = ShearAboutAt * View * Proj;
	TheShaderManager->ShaderConst.ShadowMap.ShadowCameraToLight[MapOrtho] = TheRenderManager->InvViewProjMatrix * TheShaderManager->ShaderConst.ShadowMap.ShadowViewProj;
	BillboardRight = { View._11, View._21, View._31, 0.0f };
	BillboardUp    = { View._12, View._22, View._32, 0.0f };
	GetShadowFrustum(MapOrtho, &TheShaderManager->ShaderConst.ShadowMap.ShadowViewProj);
}

// Anchor-relative variant of SetupShadowMapMatrices for the cached directional regions. The light matrix
// is built with the snapped anchor at the ORIGIN (not absolute world coords) so all bake/sample math stays
// near zero — using absolute world coords (~1e5) here destroys float32 precision and flickers shadow edges.
// Anchor is the caller's world-space bake centre (texel-snapped, see BakeStaticRegion).
void ShadowManager::SetupCachedRegionMatrices(ShadowMapTypeEnum ShadowMapType, SettingsShadowStruct::ExteriorsStruct* ShadowsExteriors, D3DXVECTOR4* SunDir, const D3DXVECTOR3& Anchor) {
	D3DXMATRIX ViewProj = ApplyRegionProjection(ShadowMapType, ShadowsExteriors, SunDir, Anchor);
	int r = ShadowMapType - MapNear;
	Regions[r].BakedViewProj = ViewProj;
	Regions[r].AnchorPos     = Anchor;
	Regions[r].BakedSunDir   = *SunDir;
	Regions[r].Valid         = true;
	Regions[r].FingerprintStale = true;
	TreeCompositeDirty[r]    = true;
}

D3DXMATRIX ShadowManager::ApplyRegionProjection(ShadowMapTypeEnum ShadowMapType, SettingsShadowStruct::ExteriorsStruct* ShadowsExteriors, D3DXVECTOR4* SunDir, const D3DXVECTOR3& Anchor) {
	float FarPlane = ShadowsExteriors->ShadowMapFarPlane;
	float Radius   = ShadowsExteriors->ShadowMapRadius[ShadowMapType];

	// Anchor-relative: look-at at the origin, eye up the sun direction; the
	// apply re-bases receivers to the anchor before this matrix.
	D3DXVECTOR3 Up(0.0f, 0.0f, 1.0f);
	D3DXVECTOR3 AtRel(0.0f, 0.0f, 0.0f);
	D3DXVECTOR3 Eye(FarPlane * SunDir->x, FarPlane * SunDir->y, FarPlane * SunDir->z);
	D3DXMATRIX View, Proj;
	D3DXMatrixLookAtRH(&View, &Eye, &AtRel, &Up);
	D3DXMatrixOrthoRH(&Proj, 2.0f * Radius, (1 + SunDir->z) * Radius, 0.0f, 2.0f * FarPlane);
	D3DXMATRIX ViewProj = View * Proj;
	CollectAnchor = Anchor;

	// Publish as this pass's ShadowViewProj for RenderShadowMap's vertex path,
	// with the culling frustum and billboard vectors, as SetupShadowMapMatrices.
	TheShaderManager->ShaderConst.ShadowMap.ShadowViewProj = ViewProj;
	BillboardRight = { View._11, View._21, View._31, 0.0f };
	BillboardUp    = { View._12, View._22, View._32, 0.0f };
	GetShadowFrustum(ShadowMapType, &TheShaderManager->ShaderConst.ShadowMap.ShadowViewProj);
	return ViewProj;
}

// Recompute the apply-pass sample matrix from the CURRENT camera each frame. BakedViewProj is
// world->light and InvViewProjMatrix is current-clip->world, so the product maps current screen depth
// into the cached (possibly stale) light space correctly.
void ShadowManager::PublishCachedRegionSampleMatrix(ShadowMapTypeEnum ShadowMapType) {
	int r = ShadowMapType - MapNear;
	// Baked anchor-relative; InvViewProjMatrix yields camera-relative world, so
	// translate by (Camera - Anchor) first. Both are near the player, keeping it
	// small and precise.
	D3DXVECTOR3& A = Regions[r].AnchorPos;
	D3DXMATRIX Trans;
	D3DXMatrixTranslation(&Trans, TheRenderManager->CameraPosition.x - A.x, TheRenderManager->CameraPosition.y - A.y, TheRenderManager->CameraPosition.z - A.z);
	TheShaderManager->ShaderConst.ShadowMap.ShadowCameraToLight[ShadowMapType] = TheRenderManager->InvViewProjMatrix * Trans * Regions[r].BakedViewProj;
}

// Advance the static crossfade on REAL time, not game time. An accelerated timescale is one of the
// cases this fade exists to smooth, so the fade must still last FadeTime wall-clock seconds there.
void ShadowManager::AdvanceStaticFade() {
	double NowMs = TheFrameRateManager->GetPerformance();
	if (StaticFadeT >= 1.0f) { StaticFadeLastMs = NowMs; return; }
	double Delta = NowMs - StaticFadeLastMs;
	StaticFadeLastMs = NowMs;
	if (Delta <= 0.0) return; // clock hiccup / same-millisecond frame
	float FadeTime = TheSettingManager->SettingsShadows.Exteriors.FadeTime;
	if (FadeTime <= 0.0f) { StaticFadeT = 1.0f; return; }
	StaticFadeT += (float)(Delta / (1000.0 * (double)FadeTime));
	if (StaticFadeT > 1.0f) StaticFadeT = 1.0f;
}

// Snapshot BOTH cached maps and their matrices as the crossfade's source, then restart the clock.
// Both, even when only one region is about to rebake, for the reason given on StaticFadeT: the pair
// has to stay consistent or the near->far fallback mixes states across the cascade boundary.
void ShadowManager::BeginStaticCrossfade() {
	if (!StaticFadeEnabled()) return;
	IDirect3DDevice9* Device = TheRenderManager->device;
	for (int i = 0; i < 2; i++) {
		if (!Regions[i].Valid || !ShadowMapSurfacePrev[i]) { Regions[i].PrevValid = false; continue; }
		// Prev is a default-pool target with undefined contents until this blit
		// fills it; on failure leave PrevValid false rather than fade from garbage.
		if (FAILED(Device->StretchRect(ShadowMapSurface[MapNear + i], NULL, ShadowMapSurfacePrev[i], NULL, D3DTEXF_NONE))) {
			Regions[i].PrevValid = false;
			continue;
		}
		Regions[i].PrevBakedViewProj = Regions[i].BakedViewProj;
		Regions[i].PrevAnchorPos     = Regions[i].AnchorPos;
		Regions[i].PrevValid         = true;
	}
	// Nothing to fade FROM unless both halves of the pair have history.
	StaticFadeT = (Regions[0].PrevValid && Regions[1].PrevValid) ? 0.0f : 1.0f;
}

// A rebake that follows a big jump — fast travel, coc, a load door — has no ground in common with the
// previous maps, so crossfading would drape the old location's shadows over the new one for FadeTime
// seconds. Snap instead. Each region is compared against ITS OWN radius, not a shared one: MapNear's
// radius (2048 by default) is far smaller than MapFar's (8192), and normal drift can never trip
// either -- near's rebake trigger is RebakeMarginNear * its radius (0.25 * 2048 = 512, well under
// 2048) and far's is RebakeMarginFar * its radius (0.5 * 8192 = 4096, under 8192) -- so a per-region
// test still only fires on an actual teleport, not on drift, while correctly catching a jump that
// clears near's smaller box but not far's larger one (e.g. a mine exit a few cells away).
void ShadowManager::SnapStaticFadeIfTeleported(SettingsShadowStruct::ExteriorsStruct* S) {
	if (!StaticFadeEnabled() || StaticFadeT >= 1.0f) return;
	for (int i = 0; i < 2; i++) {
		if (!Regions[i].PrevValid) { StaticFadeT = 1.0f; return; }
		D3DXVECTOR3 D = Regions[i].AnchorPos - Regions[i].PrevAnchorPos;
		float Len = D3DXVec3Length(&D);
		if (Len > S->ShadowMapRadius[MapNear + i]) { StaticFadeT = 1.0f; return; }
	}
}

bool ShadowManager::LeftStaticRegions(SettingsShadowStruct::ExteriorsStruct* S) {
	for (int i = 0; i < 2; i++) {
		D3DXVECTOR3 Drift = LookAtPosition - Regions[i].AnchorPos;
		if (D3DXVec3Length(&Drift) > S->ShadowMapRadius[MapNear + i]) return true;
	}
	return false;
}

// Publish the crossfade scalar and, only while one is in flight, the previous bake's sample matrices.
// The matrix math mirrors PublishCachedRegionSampleMatrix exactly — current clip -> camera-relative
// world, translated by (Camera - Anchor) to reach anchor-relative world, then the baked projection —
// but reads the Prev* fields.
void ShadowManager::PublishStaticFadeConstants() {
	auto& Sm = TheShaderManager->ShaderConst.ShadowMap;
	Sm.ShadowFadeData.x = StaticFadeEnabled() ? StaticFadeT : 1.0f;
	if (Sm.ShadowFadeData.x >= 1.0f) return;
	for (int i = 0; i < 2; i++) {
		D3DXVECTOR3& A = Regions[i].PrevAnchorPos;
		D3DXMATRIX Trans;
		D3DXMatrixTranslation(&Trans, TheRenderManager->CameraPosition.x - A.x, TheRenderManager->CameraPosition.y - A.y, TheRenderManager->CameraPosition.z - A.z);
		Sm.ShadowCameraToLightPrev[i] = TheRenderManager->InvViewProjMatrix * Trans * Regions[i].PrevBakedViewProj;
	}
}

// A cached region is due for a rebake when it is invalid, the look-at focus has left the guard band
// the map was baked to cover, or the sun has rotated past the interval. Near uses a small margin
// (rebakes more often); far uses a large one (rarely).
bool ShadowManager::RegionNeedsRebake(ShadowMapTypeEnum ShadowMapType) {
	int r = ShadowMapType - MapNear;
	CachedRegion& Reg = Regions[r];
	if (!Reg.Valid) return true;

	// No rebake mid-crossfade: both buffers hold depths, which cannot be lerped
	// into a partial state. Forced bakes bypass this by not calling here.
	if (StaticFadeEnabled() && StaticFadeT < 1.0f) return false;

	SettingsShadowStruct::ExteriorsStruct* S = SelectExteriorShadowSettings();
	float Radius = S->ShadowMapRadius[ShadowMapType];
	float MarginFrac = (ShadowMapType == MapNear) ? S->RebakeMarginNear : S->RebakeMarginFar;
	D3DXVECTOR3 Drift = LookAtPosition - Reg.AnchorPos;
	if (D3DXVec3Length(&Drift) > Radius * MarginFrac) return true;

	D3DXVECTOR4* Sun = &TheShaderManager->ShaderConst.ShadowMap.ShadowLightDir;
	float SunDot = Sun->x * Reg.BakedSunDir.x + Sun->y * Reg.BakedSunDir.y + Sun->z * Reg.BakedSunDir.z;
	if (SunDot < S->RebakeSunInterval) return true;

	return false;
}

// Rebake a cached region's STATIC depth only (Near or Far) around the current look-at: world-anchored
// matrices, world-space collection, statics filtered out of the pool (actors are dynamic and draw via
// the per-frame overlay instead), then drawn into the persistent ShadowMapSurface[ShadowMapType].
// The anchor is snapped to the shadow-map texel grid so reused/rebaked maps don't shimmer.
void ShadowManager::BakeStaticRegion(ShadowMapTypeEnum ShadowMapType, SettingsShadowStruct::ExteriorsStruct* S, D3DXVECTOR4* SunDir) {
	float TexelWorld = (2.0f * S->ShadowMapRadius[ShadowMapType]) / (float)S->ShadowMapSize[ShadowMapType];
	D3DXVECTOR3 Anchor;
	Anchor.x = floorf(LookAtPosition.x / TexelWorld) * TexelWorld;
	Anchor.y = floorf(LookAtPosition.y / TexelWorld) * TexelWorld;
	Anchor.z = floorf(LookAtPosition.z / TexelWorld) * TexelWorld;
	SetupCachedRegionMatrices(ShadowMapType, S, SunDir, Anchor);
	DrawStaticRegion(ShadowMapType, S, SunDir);
}

// Redraw a cached region with the anchor and sun it was last baked with, so the only change in the map
// is whatever moved in the world. Leaves the drift and sun-interval triggers exactly where they were.
void ShadowManager::RedrawStaticRegionInPlace(ShadowMapTypeEnum ShadowMapType, SettingsShadowStruct::ExteriorsStruct* S) {
	int r = ShadowMapType - MapNear;
	D3DXVECTOR3 Anchor = Regions[r].AnchorPos;
	D3DXVECTOR4 SunDir = Regions[r].BakedSunDir;
	SetupCachedRegionMatrices(ShadowMapType, S, &SunDir, Anchor);
	DrawStaticRegion(ShadowMapType, S, &SunDir);
}

// Collect and draw a cached region's statics against the matrices SetupCachedRegionMatrices published.
void ShadowManager::DrawStaticRegion(ShadowMapTypeEnum ShadowMapType, SettingsShadowStruct::ExteriorsStruct* S, D3DXVECTOR4* SunDir) {
	CollectWorldSpace = true;
	BuildExteriorGeoItems(S, ShadowMapType);
	// Rigid statics only: skinned geometry (GeoData == NULL) is camera-relative
	// and goes to the per-frame overlay with the actors. Dynamic trees are left
	// out too and composited over this bake every frame instead.
	int r = ShadowMapType - MapNear;
	bool DropTrees = TreesDynamic[r];
	int w = 0;
	for (int i = 0; i < ShadowGeoCount; i++) {
		ShadowGeoItem& Item = ShadowGeoPool[i];
		if (Item.IsActor || Item.GeoData == NULL) continue;
		if (DropTrees && Item.IsTree) continue;
		ShadowGeoPool[w++] = Item;
	}
	ShadowGeoCount = w;
	RenderShadowMap(ShadowMapType, S, &LookAtPosition, SunDir, &TheShaderManager->ShaderConst.Shadow.Data, false, DropTrees ? StaticMapSurface[r] : NULL);
	CollectWorldSpace = false;
}

// Per-frame actor overlay (MapSkin): actors and skinned geometry only, terrain skipped (statics and
// terrain are already covered by the cached near/far bakes). Camera-relative (matches RenderSkinnedGeo),
// with its own sample matrix (TESR_ShadowCameraToLightTransformSkin) min-combined with the near term in
// the apply shader.
void ShadowManager::RenderActorOverlay(SettingsShadowStruct::ExteriorsStruct* S, D3DXVECTOR4* SunDir) {
	FrameProfiler::GpuScope OverlayGpu(FrameProfiler::Gpu_ActorOverlay);
	// Projected exactly like the near region (same anchor and baked sun), only camera-relative. The apply
	// consults this overlay only inside the near box; centred anywhere else, part of the near box would
	// fall outside it and lose its shadows, which shows up as a lit strip along the cascade boundary.
	bool NearBaked = Regions[0].Valid;
	D3DXVECTOR3 Center = NearBaked ? Regions[0].AnchorPos : LookAtPosition;
	D3DXVECTOR3 At = Center - D3DXVECTOR3(TheRenderManager->CameraPosition.x, TheRenderManager->CameraPosition.y, TheRenderManager->CameraPosition.z);
	D3DXVECTOR4* OverlaySunDir = NearBaked ? &Regions[0].BakedSunDir : SunDir;
	SetupShadowMapMatrices(MapSkin, S, &At, OverlaySunDir);
	SetupOverlayViewCull(S, OverlaySunDir);
	// CollectSkinnedOnly drops rigid non-actor statics during the walk, leaving
	// only the camera-relative skinned and actor casters.
	CollectSkinnedOnly = true;
	BuildExteriorGeoItems(S, MapSkin);
	CollectSkinnedOnly = false;
	OverlayViewCull = false;
	FrameProfiler::Count(FrameProfiler::Cnt_ActorItems, ShadowGeoCount);
	PublishSkinBounds(S);
	RenderShadowMap(MapSkin, S, &At, OverlaySunDir, &TheShaderManager->ShaderConst.Shadow.Data, /*SkipTerrain=*/true);
}

// The overlay is read only where the camera looks (the apply and the main-pass shaders) and at the
// player (the sun-shadow probe). A caster's shadow leaves it along the sun ray, so the region it can
// darken is its bound swept away from the sun across the map. Camera-relative planes through the eye,
// built from the same camera and frustum as SetupSceneCamera's projection.
// Camera-relative planes through the eye bounding what the camera sees: in front, left, right and
// bottom. No top plane: water reflections show what lies above the view. False without a camera.
static bool BuildViewCullPlanes(D3DXPLANE* Planes) {
	NiCamera* Camera = WorldSceneGraph ? WorldSceneGraph->camera : NULL;
	if (!Camera || Camera->Frustum.Ortho) return false;
	NiMatrix33* R = &Camera->m_worldTransform.rot;
	D3DXVECTOR3 Forward(R->data[0][0], R->data[1][0], R->data[2][0]);
	D3DXVECTOR3 Up(R->data[0][1], R->data[1][1], R->data[2][1]);
	D3DXVECTOR3 Right(R->data[0][2], R->data[1][2], R->data[2][2]);
	NiFrustum* F = &Camera->Frustum;
	D3DXVECTOR3 Normals[4] = {
		Forward,                       // in front of the eye
		Right - F->Left * Forward,     // x >= Left * z
		F->Right * Forward - Right,    // x <= Right * z
		Up - F->Bottom * Forward,      // y >= Bottom * z
	};
	for (int i = 0; i < 4; i++) {
		D3DXVec3Normalize(&Normals[i], &Normals[i]);
		Planes[i] = D3DXPLANE(Normals[i].x, Normals[i].y, Normals[i].z, 0.0f);
	}
	return true;
}

void ShadowManager::SetupOverlayViewCull(SettingsShadowStruct::ExteriorsStruct* S, const D3DXVECTOR4* SunDir) {
	static const float kKeepLift = 64.0f;    // keep sphere centre above the player's feet
	static const float kKeepRadius = 192.0f; // covers the probe points, all within ~130 units of the feet
	OverlayViewCull = false;
	if (!S->SkinViewCull || !BuildViewCullPlanes(OverlayViewPlanes)) return;
	float Reach = 2.0f * S->ShadowMapRadius[MapSkin];
	OverlaySweep = D3DXVECTOR3(-SunDir->x, -SunDir->y, -SunDir->z) * Reach;
	const D3DXVECTOR4& Cam = TheRenderManager->CameraPosition;
	OverlayKeepCenter = D3DXVECTOR3(Player->pos.x - Cam.x, Player->pos.y - Cam.y, Player->pos.z + kKeepLift - Cam.z);
	OverlayKeepRadius = kKeepRadius * Player->scale;
	OverlayViewCull = true;
}

bool ShadowManager::OverlayCasterMatters(const D3DXVECTOR3& Center, float Radius) const {
	static const float kCasterPadding = 64.0f; // skinned bounds trail the animated pose
	float R = Radius + kCasterPadding;
	D3DXVECTOR3 End = Center + OverlaySweep;
	bool InView = true;
	for (int i = 0; i < 4 && InView; i++)
		if (D3DXPlaneDotCoord(&OverlayViewPlanes[i], &Center) < -R && D3DXPlaneDotCoord(&OverlayViewPlanes[i], &End) < -R) InView = false;
	if (InView) return true;
	D3DXVECTOR3 ToKeep = OverlayKeepCenter - Center;
	float SweepLenSq = D3DXVec3LengthSq(&OverlaySweep);
	float t = SweepLenSq > 0.0f ? D3DXVec3Dot(&ToKeep, &OverlaySweep) / SweepLenSq : 0.0f;
	t = max(0.0f, min(1.0f, t));
	D3DXVECTOR3 Gap = ToKeep - OverlaySweep * t;
	float Reach = R + OverlayKeepRadius;
	return D3DXVec3LengthSq(&Gap) <= Reach * Reach;
}

// Publishes ShadowSkinBounds: the union of the overlay casters' footprints in the skin map's UV space,
// widened by the apply's PCF reach. The map is cleared to the far depth and holds nothing else, so
// a receiver outside this rectangle reads only cleared texels and is exactly lit by the overlay.
// Skinned bounds can trail the animated pose, hence the generous per-caster padding.
void ShadowManager::PublishSkinBounds(SettingsShadowStruct::ExteriorsStruct* S) {
	static const float kCasterPadding = 64.0f;  // world units added to each caster's bound radius
	static const float kKernelReachTexels = 3.0f; // the apply's 5x5 kernel reads 2 texels out, +1 for the bilinear tap

	const D3DXMATRIX& M = TheShaderManager->ShaderConst.ShadowMap.ShadowViewProj;
	// Orthographic, so a sphere's clip extent is its radius times each output row's length.
	float ScaleX = sqrtf(M._11 * M._11 + M._21 * M._21 + M._31 * M._31);
	float ScaleY = sqrtf(M._12 * M._12 + M._22 * M._22 + M._32 * M._32);
	float MinU = FLT_MAX, MinV = FLT_MAX, MaxU = -FLT_MAX, MaxV = -FLT_MAX;
	for (int i = 0; i < ShadowGeoCount; i++) {
		const ShadowGeoItem& Item = ShadowGeoPool[i];
		const D3DXVECTOR3& C = Item.Center;
		float ClipX = C.x * M._11 + C.y * M._21 + C.z * M._31 + M._41;
		float ClipY = C.x * M._12 + C.y * M._22 + C.z * M._32 + M._42;
		float R = Item.Radius + kCasterPadding;
		MinU = min(MinU, (ClipX - R * ScaleX) * 0.5f + 0.5f);
		MaxU = max(MaxU, (ClipX + R * ScaleX) * 0.5f + 0.5f);
		MinV = min(MinV, (ClipY + R * ScaleY) * -0.5f + 0.5f);
		MaxV = max(MaxV, (ClipY - R * ScaleY) * -0.5f + 0.5f);
	}
	D3DXVECTOR4& Bounds = TheShaderManager->ShaderConst.ShadowMap.ShadowSkinBounds;
	if (!ShadowGeoCount) {
		Bounds = D3DXVECTOR4(2.0f, 2.0f, -1.0f, -1.0f);
		return;
	}
	float Reach = kKernelReachTexels / (float)S->ShadowMapSize[MapNear];
	Bounds = D3DXVECTOR4(MinU - Reach, MinV - Reach, MaxU + Reach, MaxV + Reach);
}

// Latches which regions draw their trees per frame. A region whose mode changed is invalidated, because
// its current bake either holds the trees or is missing them, and the composite assumes the opposite.
void ShadowManager::UpdateDynamicTreeRegions(SettingsShadowStruct::ExteriorsStruct* S) {
	for (int r = 0; r < 2; r++) {
		ShadowMapTypeEnum Type = (ShadowMapTypeEnum)(MapNear + r);
		bool Wanted = S->DynamicTrees && (r == 0 || S->DynamicTreesFar);
		bool Dynamic = Wanted && StaticMapSurface[r] && S->Enabled[Type] && S->Forms[Type].Trees;
		if (Dynamic != TreesDynamic[r]) {
			TreesDynamic[r] = Dynamic;
			Regions[r].Valid = false;
			TreeCompositeDirty[r] = true;
		}
	}
}

// Rebuilds a dynamic-tree region's live map: copies its static-only bake in, then draws the region's
// trees over it with their current wind pose and collision bend, against the region's baked projection
// so they line up with the statics. MIN blending keeps the depth nearer the light, so no depth buffer
// is needed. The live map is what every consumer samples: the apply, the crossfade copies, the sun
// shadow probe and volumetric light.
// FrameProfiler: how far instancing could collapse a composite's tree draws. Branches group by
// vertex buffer; leaves also by their leaf table, which the leaf path uploads per draw.
static void CountTreeInstanceGroups(const std::vector<ShadowManager::ShadowGeoItem>& Pool, int Count, int Region) {
	static std::unordered_set<const void*> Branches;
	static std::set<std::pair<const void*, const void*>> Leaves;
	Branches.clear();
	Leaves.clear();
	unsigned int BranchItems = 0, LeafItems = 0;
	for (int i = 0; i < Count; i++) {
		NiGeometry* Geo = Pool[i].Geo;
		if (!Pool[i].GeoData) continue;
		if (Geo->m_parent && Geo->m_parent->m_pcName && !memcmp(Geo->m_parent->m_pcName, "Leaves", 6)) {
			SpeedTreeLeafShaderProperty* Prop = (SpeedTreeLeafShaderProperty*)Geo->GetProperty(NiProperty::PropertyType::kType_Lighting);
			Leaves.insert({ Pool[i].GeoData, Prop ? (const void*)Prop->leafData : NULL });
			LeafItems++;
		} else {
			Branches.insert(Pool[i].GeoData);
			BranchItems++;
		}
	}
	int Base = Region == 0 ? FrameProfiler::Cnt_TreeBranchesNear : FrameProfiler::Cnt_TreeBranchesFar;
	FrameProfiler::Count(Base + 0, BranchItems);
	FrameProfiler::Count(Base + 1, (unsigned int)Branches.size());
	FrameProfiler::Count(Base + 2, LeafItems);
	FrameProfiler::Count(Base + 3, (unsigned int)Leaves.size());
}

void ShadowManager::CompositeDynamicTrees(ShadowMapTypeEnum ShadowMapType, SettingsShadowStruct::ExteriorsStruct* S) {
	ScopeTimer profile(Phase_TreeComposite);
	int r = ShadowMapType - MapNear;
	FrameProfiler::GpuScope TreesGpu(r == 0 ? FrameProfiler::Gpu_TreesNear : FrameProfiler::Gpu_TreesFar);
	if (!ShadowMapSurface[ShadowMapType]) return;
	{
		FrameProfiler::GpuScope CopyGpu(r == 0 ? FrameProfiler::Gpu_TreesCopyNear : FrameProfiler::Gpu_TreesCopyFar);
		if (FAILED(TheRenderManager->device->StretchRect(StaticMapSurface[r], NULL, ShadowMapSurface[ShadowMapType], NULL, D3DTEXF_NONE))) return;
	}
	ApplyRegionProjection(ShadowMapType, S, &Regions[r].BakedSunDir, Regions[r].AnchorPos);
	CollectWorldSpace = true;
	CollectTreesOnly = true;
	BuildExteriorGeoItems(S, ShadowMapType);
	CollectTreesOnly = false;
	FrameProfiler::Count(r == 0 ? FrameProfiler::Cnt_TreeItemsNear : FrameProfiler::Cnt_TreeItemsFar, ShadowGeoCount);
	if (FrameProfiler::Active) CountTreeInstanceGroups(ShadowGeoPool, ShadowGeoCount, r);
	TreeWindPass = true;
	RenderShadowMap(ShadowMapType, S, &LookAtPosition, &Regions[r].BakedSunDir, &TheShaderManager->ShaderConst.Shadow.Data, /*SkipTerrain=*/true, ShadowMapSurface[ShadowMapType], /*MinBlend=*/true);
	TreeWindPass = false;
	CollectWorldSpace = false;
}

static const float MinRadii[4] = { 9.0f, 100.0f, 100.0f, 0.0f }; // Near, Far, Ortho, Skin

// Fingerprints the statics each cached region's bake draws: CollectCellGeo's eligibility plus
// DrawStaticRegion's actor/tree filter, culled at the ref root against the region's baked frustum.
// Root-level is enough: a root under the map's MinRadius has no leaf the bake could draw. A superset
// is harmless (at worst a spurious redraw); a subset would miss moves, so this must not cull harder
// than the bake. One walk covers both regions.
void ShadowManager::ComputeStaticFingerprints(SettingsShadowStruct::ExteriorsStruct* S, UInt64* Out) {
	Out[0] = Out[1] = 0;
	SettingsShadowStruct::ExcludedFormsList* ExcludedForms = &S->ExcludedForms;
	bool HasExcluded = ExcludedForms->size() > 0;
	auto FingerprintCell = [&](TESObjectCELL* Cell) {
		if (!Cell) return;
		for (TList<TESObjectREFR>::Entry* Entry = &Cell->objectList.First; Entry; Entry = Entry->next) {
			TESObjectREFR* Ref = Entry->item;
			NiNode* Node;
			if (!Ref || !(Node = Ref->GetNode()) || (Ref->flags & TESForm::FormFlags::kFormFlags_NotCastShadows)) continue;
			TESForm* Form = Ref->baseForm;
			UInt8 TypeID = Form->formType;
			if (!IsShadowCastableType(TypeID) || IsActorFormType(TypeID)) continue;
			if (HasExcluded && std::binary_search(ExcludedForms->begin(), ExcludedForms->end(), Form->refID)) continue;
			NiBound* Bound = Node->GetWorldBound();
			if (!Bound) continue;
			bool IsTree = (TypeID == TESForm::FormType::kFormType_Tree);
			UInt64 Hash = 0;
			bool Hashed = false;
			for (int r = 0; r < 2; r++) {
				ShadowMapTypeEnum Type = (ShadowMapTypeEnum)(MapNear + r);
				if (!Regions[r].Valid || !FormsAllows(&S->Forms[Type], TypeID)) continue;
				if (IsTree && TreesDynamic[r]) continue;
				if (Bound->Radius < MinRadii[Type]) continue;
				D3DXVECTOR3 Center(Bound->Center.x - Regions[r].AnchorPos.x, Bound->Center.y - Regions[r].AnchorPos.y, Bound->Center.z - Regions[r].AnchorPos.z);
				if (!SphereInShadowFrustum(Type, Center, Bound->Radius)) continue;
				if (!Hashed) { Hash = RefPoseHash(Node); Hashed = true; }
				Out[r] += Hash;
			}
		}
	};
	if (Player->GetWorldSpace()) {
		for (UInt32 x = 0; x < *SettingGridsToLoad; x++)
			for (UInt32 y = 0; y < *SettingGridsToLoad; y++)
				FingerprintCell(Tes->gridCellArray->GetCell(x, y));
	}
	else {
		FingerprintCell(Player->parentCell);
	}
}

// Catches statics that moved while the camera and sun did not: scripted SetPos/SetAngle, havok
// clutter, items picked up or dropped, Enable/Disable. A changed region is redrawn IN PLACE, so
// nothing but the moved caster's shadow changes. That needs no crossfade, and it is safe mid-fade:
// the fade's source copy is left alone and the fade simply continues toward the corrected map.
void ShadowManager::RedrawMovedStaticRegions(SettingsShadowStruct::ExteriorsStruct* S) {
	ScopeTimer profile(Phase_StaticMoveCheck);
	UInt64 Fingerprints[2];
	ComputeStaticFingerprints(S, Fingerprints);
	for (int r = 0; r < 2; r++) {
		if (!Regions[r].Valid) continue;
		if (!Regions[r].FingerprintStale && Fingerprints[r] != Regions[r].Fingerprint) {
			RedrawStaticRegionInPlace((ShadowMapTypeEnum)(MapNear + r), S);
			ProfileCount(Cnt_MovedStaticRedraws);
		}
		// Taken after any bake this frame, so a fresh bake's own fingerprint is its baseline.
		Regions[r].Fingerprint = Fingerprints[r];
		Regions[r].FingerprintStale = false;
	}
}

void ShadowManager::RenderShadowMapCellTerrain(TESObjectCELL* Cell, ShadowMapTypeEnum ShadowMapType, D3DXVECTOR4* ShadowData) {
	NiNode* CellNode = Cell->niNode;
	for (int i = 2; i < 6; i++) {
		NiNode* TerrainNode = (NiNode*)CellNode->m_children.data[i];
		if (TerrainNode->m_children.end) RenderTerrain(TerrainNode->m_children.data[0], ShadowMapType, ShadowData);
	}
}

// Append one cell's eligible shadow-casting refs to ShadowGeoPool. Node/flag/excluded/type/Forms
// eligibility and the ref-root frustum cull are resolved here; CollectExteriorGeo then walks the
// accepted sub-trees. A NULL cell is skipped, so callers can pass a grid slot without checking.
void ShadowManager::CollectCellGeo(TESObjectCELL* Cell, SettingsShadowStruct::FormsStruct* Forms, SettingsShadowStruct::ExcludedFormsList* ExcludedForms, bool HasWater, ShadowMapTypeEnum ShadowMapType) {
	if (!Cell) return;
	bool HasExcluded = ExcludedForms->size() > 0;
	TList<TESObjectREFR>::Entry* Entry = &Cell->objectList.First;
	for (; Entry; Entry = Entry->next) {
		TESObjectREFR* Ref = Entry->item;
		NiNode* Node;
		if (!Ref || !(Node = Ref->GetNode()) || (Ref->flags & TESForm::FormFlags::kFormFlags_NotCastShadows)) continue;
		TESForm* Form = Ref->baseForm;
		UInt8 TypeID = Form->formType;
		if (CollectTreesOnly && TypeID != TESForm::FormType::kFormType_Tree) continue;
		if (!IsShadowCastableType(TypeID)) continue;
		if (!FormsAllows(Forms, TypeID)) continue;
		if (HasExcluded && std::binary_search(ExcludedForms->begin(), ExcludedForms->end(), Form->refID)) continue;
		NiBound* RootBound = Node->GetWorldBound();
		if (!RootBound) continue;
		D3DXVECTOR3 RootCenter;
		if (CollectWorldSpace) { RootCenter.x = RootBound->Center.x - CollectAnchor.x; RootCenter.y = RootBound->Center.y - CollectAnchor.y; RootCenter.z = RootBound->Center.z - CollectAnchor.z; }
		else { RootCenter.x = RootBound->Center.x - TheRenderManager->CameraPosition.x; RootCenter.y = RootBound->Center.y - TheRenderManager->CameraPosition.y; RootCenter.z = RootBound->Center.z - TheRenderManager->CameraPosition.z; }
		if (!SphereInShadowFrustum(ShadowMapType, RootCenter, RootBound->Radius)) continue; // whole-subtree cull
		if (OverlayViewCull) {
			bool Matters = OverlayCasterMatters(RootCenter, RootBound->Radius);
			ProfileCount(Matters ? Cnt_OverlayRefsKept : Cnt_OverlayRefsCulled);
			if (!Matters) continue;
		}
		bool IsActorRef = (TypeID >= TESForm::FormType::kFormType_NPC && TypeID <= TESForm::FormType::kFormType_LeveledCreature);
		bool IsTreeRef = (TypeID == TESForm::FormType::kFormType_Tree);
		if (ShadowMapType == MapSkin && IsActorRef) ActorNormalRoots.insert(Node);
		CollectExteriorGeo(Node, HasWater, ShadowMapType, IsActorRef, IsTreeRef);
	}
}

// Flatten every frustum-visible, Forms-allowed shadow-casting ref into ShadowGeoPool once per frame.
// World transforms, bounds, the water test, the per-geo leaf cull, the MinRadius cut, and instancing
// eligibility are all resolved here; RenderShadowMap then draws the flat list with no further culling.
//
// Like BuildPointGeoLists, the ONLY interior/exterior distinction is which ref list to walk. An
// interior flagged BehaveLikeExterior passes IsExteriorLike() and so runs these passes, but has no
// loaded exterior grid -- walking gridCellArray there collected nothing, leaving every map empty
// (precipitation was occluded by nothing at all in such cells).
void ShadowManager::BuildExteriorGeoItems(SettingsShadowStruct::ExteriorsStruct* ShadowsExteriors, ShadowMapTypeEnum ShadowMapType) {
	ShadowGeoCount = 0;
	SettingsShadowStruct::ExcludedFormsList* ExcludedForms = &ShadowsExteriors->ExcludedForms;
	bool HasWater = TheShaderManager->ShaderConst.HasWater;
	SettingsShadowStruct::FormsStruct* Forms = &ShadowsExteriors->Forms[ShadowMapType];
	if (Player->GetWorldSpace()) {
		for (UInt32 x = 0; x < *SettingGridsToLoad; x++)
			for (UInt32 y = 0; y < *SettingGridsToLoad; y++)
				CollectCellGeo(Tes->gridCellArray->GetCell(x, y), Forms, ExcludedForms, HasWater, ShadowMapType);
	}
	else {
		CollectCellGeo(Player->parentCell, Forms, ExcludedForms, HasWater, ShadowMapType);
	}
}

// Recursive collector: walks one ref's sub-tree and appends drawable geometry to ShadowGeoPool.
// Mirrors the old RenderObjectInstanced traversal/filters, but precomputes and stores per-geo
// state instead of drawing. Anything Render()/RenderSkinnedGeo() would have drawn is collected;
// anything they would have skipped (torch, no shader, submerged, no lighting property on opaque
// statics, no usable buffer) is dropped here.
void ShadowManager::CollectExteriorGeo(NiAVObject* Object, bool HasWater, ShadowMapTypeEnum ShadowMapType, bool IsActorRef, bool IsTreeRef) {
	if (!Object || (Object->m_flags & NiAVObject::kFlag_AppCulled)) return;
	void* VFT = *(void**)Object;
	if (VFT == VFTNiNode || VFT == VFTBSFadeNode || VFT == VFTBSFaceGenNiNode || VFT == VFTBSTreeNode || VFT == VFTNiLODNode) {
		// NiLODNode is an NiNode too; its inactive LODs are filtered by AppCull.
		NiNode* Node = (NiNode*)Object;
		for (int i = 0; i < Node->m_children.end; i++)
			CollectExteriorGeo(Node->m_children.data[i], HasWater, ShadowMapType, IsActorRef, IsTreeRef);
		return;
	}
	if (VFT != VFTNiTriShape && VFT != VFTNiTriStrips) return;

	NiGeometry* Geo = (NiGeometry*)Object;
	if (Geo->m_pcName && !memcmp(Geo->m_pcName, "Torch", 5)) return; // skipped by Render() anyway
	if (!Geo->shader) return;

	NiBound* Bound = Geo->GetWorldBound();
	if (!Bound) return;
	// Submerged casters still cast, since pre-water depth shadows underwater
	// receivers; HasWater is propagated but no longer gates collection.

	// Per-pass cuts: drop sub-MinRadius geometry and anything outside this
	// pass's frustum.
	if (Bound->Radius < MinRadii[ShadowMapType]) return;
	D3DXVECTOR3 Center;
	if (CollectWorldSpace) { Center.x = Bound->Center.x - CollectAnchor.x; Center.y = Bound->Center.y - CollectAnchor.y; Center.z = Bound->Center.z - CollectAnchor.z; }
	else { Center.x = Bound->Center.x - TheRenderManager->CameraPosition.x; Center.y = Bound->Center.y - TheRenderManager->CameraPosition.y; Center.z = Bound->Center.z - TheRenderManager->CameraPosition.z; }
	if (!SphereInShadowFrustum(ShadowMapType, Center, Bound->Radius)) return;

	// The buffer Render() will use: the model's, else the first skin partition's
	// (the RenderSkinnedGeo path, flagged by GeoData = NULL).
	NiGeometryBufferData* ModelBuff = Geo->geomData->BuffData;
	bool DrawViaSkin = false;
	if (!ModelBuff) {
		if (!(Geo->skinInstance && Geo->skinInstance->SkinPartition && Geo->skinInstance->SkinPartition->Partitions
			&& Geo->skinInstance->SkinPartition->Partitions[0].BuffData)) return; // not drawable
		DrawViaSkin = true;
	}

	// The overlay draws only skinned geometry and actors; skip rigid statics
	// before their bounds, matrix and instancing work.
	if (CollectSkinnedOnly && !DrawViaSkin && !IsActorRef) return;

	bool BaseInstanceable = false;
	bool HasAlphaMask = false;
	if (!DrawViaSkin) {
		bool IsLeaf = Geo->m_parent && Geo->m_parent->m_pcName && !memcmp(Geo->m_parent->m_pcName, "Leaves", 6);
		if (!IsLeaf) {
			// Render() early-outs without a lighting property, so drop it here.
			BSShaderProperty* LProp = (BSShaderProperty*)Geo->GetProperty(NiProperty::PropertyType::kType_Lighting);
			if (!LProp || !LProp->IsLightingProperty()) return;
			NiAlphaProperty* AProp = (NiAlphaProperty*)Geo->GetProperty(NiProperty::PropertyType::kType_Alpha);
			HasAlphaMask = AProp && (AProp->flags & (NiAlphaProperty::AlphaFlags::ALPHA_BLEND_MASK | NiAlphaProperty::AlphaFlags::TEST_ENABLE_MASK));
			// FVF-only / skinned excluded. Composited trees too: ShadowMapInstanced.vso reads only
			// POSITION and the instance columns, so it cannot apply the branch wind transform.
			BaseInstanceable = ModelBuff->VertexDeclaration && !Geo->skinInstance && !CollectTreesOnly;
		}
		// SpeedTree leaves draw via SetupSpeedTreeLeafShader and are never instanced.
	}

	// Overlay pieces under a texel or two (eyes, teeth, rings) cast nothing the apply can resolve.
	if (ShadowMapType == MapSkin) {
		float R = Bound->Radius;
		static const float kSizeBuckets[4] = { 2.0f, 4.0f, 8.0f, 16.0f };
		for (int b = 0; b < 4; b++) if (R < kSizeBuckets[b]) ProfileCount((ShadowCounter)(Cnt_SkinRadius2 + b));
		if (R < TheSettingManager->SettingsShadows.Exteriors.SkinMinRadius) { ProfileCount(Cnt_SkinSmallSkipped); return; }
	}
	if (ShadowGeoCount == (int)ShadowGeoPool.size()) ShadowGeoPool.emplace_back();
	ShadowGeoItem& Item = ShadowGeoPool[ShadowGeoCount++];
	Item.Geo = Geo;
	Item.GeoData = ModelBuff; // NULL => Render() takes the skinned path and ignores World
	Item.Center = Center;
	Item.Radius = Bound->Radius;
	Item.BaseInstanceable = BaseInstanceable;
	Item.HasAlphaMask = HasAlphaMask;
	Item.IsActor = IsActorRef;
	Item.IsTree = IsTreeRef;
	if (!DrawViaSkin) { if (CollectWorldSpace) CreateD3DMatrixWorld(&Item.World, &Geo->m_worldTransform); else CreateD3DMatrix(&Item.World, &Geo->m_worldTransform); }
}

// Append a pool item to its mesh's instance group (keyed by the shared NiGeometryBufferData),
// reusing the pooled index vector across passes.
void ShadowManager::AddInstance(NiGeometryBufferData* GeoData, int ItemIndex) {
	auto it = InstanceGroupIndex.find(GeoData);
	int idx;
	if (it == InstanceGroupIndex.end()) {
		idx = InstanceGroupCount++;
		if ((size_t)idx == InstancePool.size()) InstancePool.emplace_back();
		InstancePool[idx].GeoData = GeoData;
		InstancePool[idx].ItemIdx.clear(); // reuse capacity from a previous pass
		InstancePool[idx].Decl = GetInstancedDeclaration(GeoData); // resolve once per group
		InstanceGroupIndex.emplace(GeoData, idx);
	} else {
		idx = it->second;
	}
	InstancePool[idx].ItemIdx.emplace_back(ItemIndex);
}

// Build (and cache, keyed by the source declaration) a vertex declaration that appends a
// per-instance stream carrying the three world-matrix columns as TEXCOORD5/6/7.
IDirect3DVertexDeclaration9* ShadowManager::GetInstancedDeclaration(NiGeometryBufferData* GeoData) {
	IDirect3DVertexDeclaration9* Src = GeoData->VertexDeclaration;
	if (!Src) return NULL;
	auto it = InstancedDeclCache.find(Src);
	if (it != InstancedDeclCache.end()) return it->second;

	D3DVERTEXELEMENT9 Elems[MAXD3DDECLLENGTH + 4];
	UINT Num = 0;
	if (FAILED(Src->GetDeclaration(Elems, &Num)) || Num == 0 || Num > MAXD3DDECLLENGTH) {
		InstancedDeclCache[Src] = NULL;
		return NULL;
	}
	UINT Term = Num - 1; // index of the existing D3DDECL_END terminator
	WORD InstStream = (WORD)GeoData->StreamCount;
	for (int k = 0; k < 3; k++) {
		Elems[Term + k].Stream     = InstStream;
		Elems[Term + k].Offset     = (WORD)(k * 16);
		Elems[Term + k].Type       = D3DDECLTYPE_FLOAT4;
		Elems[Term + k].Method     = D3DDECLMETHOD_DEFAULT;
		Elems[Term + k].Usage      = D3DDECLUSAGE_TEXCOORD;
		Elems[Term + k].UsageIndex = (BYTE)(5 + k);
	}
	Elems[Term + 3] = D3DDECL_END();

	IDirect3DVertexDeclaration9* Combined = NULL;
	if (FAILED(TheRenderManager->device->CreateVertexDeclaration(Elems, &Combined))) Combined = NULL;
	InstancedDeclCache[Src] = Combined;
	return Combined;
}

bool ShadowManager::EnsureInstanceVB(UINT InstanceCount) {
	if (InstanceCount == 0) return false;
	if (InstanceVB && InstanceVBCapacity >= InstanceCount) return true;
	if (InstanceVB) { InstanceVB->Release(); InstanceVB = NULL; }
	UINT Cap = InstanceVBCapacity ? InstanceVBCapacity : 256;
	while (Cap < InstanceCount) Cap *= 2;
	if (FAILED(TheRenderManager->device->CreateVertexBuffer(Cap * ShadowInstanceStride, D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT, &InstanceVB, NULL))) {
		InstanceVB = NULL;
		InstanceVBCapacity = 0;
		return false;
	}
	InstanceVBCapacity = Cap;
	return true;
}

void ShadowManager::DrawInstancedGroup(NiGeometryBufferData* GeoData, const std::vector<int>& ItemIdx, IDirect3DVertexDeclaration9* Decl, const D3DMATRIX* WorldBase, size_t WorldStride) {
	IDirect3DDevice9* Device = TheRenderManager->device;
	NiDX9RenderState* RenderState = TheRenderManager->renderState;
	UINT Count = (UINT)ItemIdx.size();

	if (!Decl) return;

	// Pack each instance's camera-relative world matrix as 3 columns.
	float* Data = NULL;
	if (FAILED(InstanceVB->Lock(0, Count * ShadowInstanceStride, (void**)&Data, D3DLOCK_DISCARD))) return;
	for (UINT i = 0; i < Count; i++) {
		const D3DMATRIX& m = *(const D3DMATRIX*)((const char*)WorldBase + ItemIdx[i] * WorldStride);
		float* d = Data + i * 12;
		d[0] = m._11; d[1] = m._21; d[2]  = m._31; d[3]  = m._41;
		d[4] = m._12; d[5] = m._22; d[6]  = m._32; d[7]  = m._42;
		d[8] = m._13; d[9] = m._23; d[10] = m._33; d[11] = m._43;
	}
	InstanceVB->Unlock();

	WORD InstStream = (WORD)GeoData->StreamCount;
	for (UInt32 s = 0; s < GeoData->StreamCount; s++) {
		Device->SetStreamSource(s, GeoData->VBChip[s]->VB, 0, GeoData->VertexStride[s]);
		Device->SetStreamSourceFreq(s, D3DSTREAMSOURCE_INDEXEDDATA | Count);
	}
	Device->SetStreamSource(InstStream, InstanceVB, 0, ShadowInstanceStride);
	Device->SetStreamSourceFreq(InstStream, D3DSTREAMSOURCE_INSTANCEDATA | 1);
	Device->SetIndices(GeoData->IB);
	RenderState->SetVertexDeclaration(Decl, false);

	DrawGeoArrays(GeoData, GeoData->PrimitiveType, GeoData->VertCount);
	ProfileCount(Cnt_InstancedDraws);

	// Restore default (non-instanced) stream frequencies for subsequent draws.
	for (UInt32 s = 0; s < GeoData->StreamCount; s++) Device->SetStreamSourceFreq(s, 1);
	Device->SetStreamSourceFreq(InstStream, 1);
	Device->SetStreamSource(InstStream, NULL, 0, 0);
}

void ShadowManager::FlushInstanceGroups(D3DXVECTOR4* ShadowData) {
	NiDX9RenderState* RenderState = TheRenderManager->renderState;
	ProfileCount(Cnt_DirGroups, (UInt32)InstanceGroupCount); // unique repeated meshes this pass

	// Size the instance buffer once for the largest batchable group.
	UINT MaxGroup = 0;
	for (int i = 0; i < InstanceGroupCount; i++)
		if (InstancePool[i].ItemIdx.size() >= ShadowInstanceMinCount && InstancePool[i].ItemIdx.size() > MaxGroup) MaxGroup = (UINT)InstancePool[i].ItemIdx.size();
	bool CanInstance = MaxGroup > 0 && EnsureInstanceVB(MaxGroup);

	// Pass 1: batchable groups, instanced shader (opaque, ShadowData x = y = 0).
	bool InstancedSet = false;
	if (CanInstance) {
		for (int i = 0; i < InstanceGroupCount; i++) {
			InstanceGroup& Group = InstancePool[i];
			if (Group.ItemIdx.size() < ShadowInstanceMinCount || !Group.Decl) continue;
			if (!InstancedSet) {
				ShadowData->x = 0.0f;
				ShadowData->y = 0.0f;
				RenderState->SetVertexShader(ShadowMapInstancedVertexShader, false);
				RenderState->SetPixelShader(ShadowMapPixelShader, false);
				ShadowMapInstancedVertex->SetCT();
				ShadowMapPixel->SetCT();
				InstancedSet = true;
			}
			DrawInstancedGroup(Group.GeoData, Group.ItemIdx, Group.Decl, &ShadowGeoPool[0].World, sizeof(ShadowGeoItem));
			ProfileCount(Cnt_DirInstancedItems, (UInt32)Group.ItemIdx.size());
		}
	}

	// Pass 2: small groups and buffers without a usable declaration.
	CurrentVertex = ShadowMapVertex;
	CurrentPixel  = ShadowMapPixel;
	RenderState->SetVertexShader(ShadowMapVertexShader, false);
	RenderState->SetPixelShader(ShadowMapPixelShader, false);
	for (int i = 0; i < InstanceGroupCount; i++) {
		InstanceGroup& Group = InstancePool[i];
		bool Instanced = CanInstance && Group.ItemIdx.size() >= ShadowInstanceMinCount && Group.Decl;
		if (Instanced) continue;
		ProfileCount(Cnt_DirFallbackItems, (UInt32)Group.ItemIdx.size());
		for (int idx : Group.ItemIdx) Render(ShadowGeoPool[idx].Geo, ShadowData, &ShadowGeoPool[idx].World);
	}
}

// Queues a dynamic-tree composite item into its mesh's batch. False means it must draw on its own:
// not SpeedTree leaf or branch geometry, bent by tree collision this frame (a per-tree constant the
// batch cannot carry), or no vertex declaration to extend with the instance stream.
bool ShadowManager::AddTreeInstance(int ItemIndex) {
	ShadowGeoItem& Item = ShadowGeoPool[ItemIndex];
	NiGeometry* Geo = Item.Geo;
	if (!Item.GeoData || !Geo->m_parent) return false;
	if (Geo->m_pcName && !memcmp(Geo->m_pcName, "Torch", 5)) return false;

	std::array<const void*, 3> Key = { Item.GeoData, NULL, NULL };
	bool Leaf = Geo->m_parent->m_pcName && !memcmp(Geo->m_parent->m_pcName, "Leaves", 6);
	if (Leaf) {
		SpeedTreeLeafShaderProperty* STProp = (SpeedTreeLeafShaderProperty*)Geo->GetProperty(NiProperty::PropertyType::kType_Lighting);
		BSTreeNode* Node = (BSTreeNode*)Geo->m_parent->m_parent;
		if (!STProp || !STProp->leafData || !Node || !Node->TreeModel || !Node->TreeModel->LeavesTexture) return false;
		Key[1] = STProp->leafData;
		Key[2] = Node->TreeModel->LeavesTexture->rendererData;
	} else {
		BSShaderProperty* LProp = (BSShaderProperty*)Geo->GetProperty(NiProperty::PropertyType::kType_Lighting);
		if (!LProp || *(void**)LProp != VFTSpeedTreeBranchShaderProperty) return false;
	}
#if defined(OBLIVION)
	if (TreeCollisionReaches(Geo, &Geo->m_worldTransform)) return false;
#endif

	auto it = TreeInstanceGroupIndex.find(Key);
	int idx;
	if (it == TreeInstanceGroupIndex.end()) {
		IDirect3DVertexDeclaration9* Decl = GetInstancedDeclaration(Item.GeoData);
		if (!Decl) return false;
		idx = TreeInstanceGroupCount++;
		if ((size_t)idx == TreeInstancePool.size()) TreeInstancePool.emplace_back();
		TreeInstanceGroup& Group = TreeInstancePool[idx];
		Group.First = Geo;
		Group.GeoData = Item.GeoData;
		Group.Leaf = Leaf;
		Group.Decl = Decl;
		Group.ItemIdx.clear();
		TreeInstanceGroupIndex.emplace(Key, idx);
	} else {
		idx = it->second;
	}
	TreeInstancePool[idx].ItemIdx.emplace_back(ItemIndex);
	return true;
}

// Draws the queued tree batches. A mesh seen only once gains nothing from instancing, so those draw
// first through the regular path while its shader is still bound; the rest share the instanced
// shader, each group taking its leaf or branch constants from its first tree.
void ShadowManager::FlushTreeInstanceGroups(D3DXVECTOR4* ShadowData) {
	NiDX9RenderState* RenderState = TheRenderManager->renderState;
	const size_t MinGroup = 2;

	UINT MaxGroup = 0;
	for (int i = 0; i < TreeInstanceGroupCount; i++)
		if (TreeInstancePool[i].ItemIdx.size() >= MinGroup) MaxGroup = max(MaxGroup, (UINT)TreeInstancePool[i].ItemIdx.size());
	bool CanInstance = MaxGroup > 0 && EnsureInstanceVB(MaxGroup);

	CurrentVertex = ShadowMapVertex;
	CurrentPixel = ShadowMapPixel;
	for (int i = 0; i < TreeInstanceGroupCount; i++) {
		TreeInstanceGroup& Group = TreeInstancePool[i];
		if (CanInstance && Group.ItemIdx.size() >= MinGroup) continue;
		for (int idx : Group.ItemIdx) Render(ShadowGeoPool[idx].Geo, ShadowData, &ShadowGeoPool[idx].World);
	}
	if (!CanInstance) return;

	RenderState->SetVertexShader(ShadowMapTreeInstancedVertexShader, false);
	RenderState->SetPixelShader(ShadowMapPixelShader, false);
	for (int i = 0; i < TreeInstanceGroupCount; i++) {
		TreeInstanceGroup& Group = TreeInstancePool[i];
		if (Group.ItemIdx.size() < MinGroup) continue;
		ShadowData->y = 0.0f;
		if (Group.Leaf) SetupSpeedTreeLeafShader(Group.First, ShadowData);
		else SetupSpeedTreeBranchShader(Group.First, ShadowData);
		ShadowMapTreeInstancedVertex->SetCT();
		ShadowMapPixel->SetCT();
		TheRenderManager->PackGeometryBuffer(Group.GeoData, Group.First->geomData, NULL, Group.First->shader->ShaderDeclaration);
		DrawInstancedGroup(Group.GeoData, Group.ItemIdx, Group.Decl, &ShadowGeoPool[0].World, sizeof(ShadowGeoItem));
		FrameProfiler::Count(FrameProfiler::Cnt_TreeInstancedDraws);
		FrameProfiler::Count(FrameProfiler::Cnt_TreeInstancedPieces, (unsigned int)Group.ItemIdx.size());
	}
	RenderState->SetVertexShader(ShadowMapVertexShader, false);
}

void ShadowManager::RenderShadowMap(ShadowMapTypeEnum ShadowMapType, SettingsShadowStruct::ExteriorsStruct* ShadowsExteriors, D3DXVECTOR3* At, D3DXVECTOR4* ShadowLightDir, D3DXVECTOR4* ShadowData, bool SkipTerrain, IDirect3DSurface9* Target, bool MinBlend) {
	IDirect3DDevice9* Device = TheRenderManager->device;
	NiDX9RenderState* RenderState = TheRenderManager->renderState;
	// Enum order matches Near/Far/Ortho/Skin; composites have their own phase.
	ScopeTimer profile(MinBlend ? Phase_TreeDraw : (ShadowPhase)(Phase_PassNear + (int)ShadowMapType));

	// Never for composites: they draw only trees, whose leaves alpha-test anyway and whose bark has no
	// cutout (SetupAlphaTexture).
	AlphaEnabled = ShadowsExteriors->AlphaEnabled[ShadowMapType] && !MinBlend;
	// The caller set up the matrices and culled the pool to this map's frustum.
	if (!ShadowMapSurface[ShadowMapType]) return;
	Device->SetRenderTarget(0, Target ? Target : ShadowMapSurface[ShadowMapType]);
	Device->SetDepthStencilSurface(ShadowMapDepthSurface[ShadowMapType]);
	Device->SetViewport(&ShadowMapViewPort[ShadowMapType]);
	if (!MinBlend) Device->Clear(0L, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, D3DXCOLOR(1.0f, 0.25f, 0.25f, 0.55f), 1.0f, 0L);
	if (!ShadowsExteriors->Enabled[ShadowMapType]) return;

	RenderState->SetRenderState(D3DRS_ZENABLE, MinBlend ? D3DZB_FALSE : D3DZB_TRUE, RenderStateArgs);
	RenderState->SetRenderState(D3DRS_ZWRITEENABLE, MinBlend ? 0 : 1, RenderStateArgs);
	RenderState->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE, RenderStateArgs);
	RenderState->SetRenderState(D3DRS_ALPHABLENDENABLE, MinBlend ? 1 : 0, RenderStateArgs);
	if (MinBlend) RenderState->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_MIN, RenderStateArgs);
	RenderState->SetVertexShader(ShadowMapVertexShader, false);
	RenderState->SetPixelShader(ShadowMapPixelShader, false);
	Device->BeginScene();
	// Terrain lives only in the exterior grid, so interiors have none to draw.
	if (!SkipTerrain && Player->GetWorldSpace()) {
		gTerrainBucket = true;
		for (UInt32 x = 0; x < *SettingGridsToLoad; x++)
			for (UInt32 y = 0; y < *SettingGridsToLoad; y++)
				if (TESObjectCELL* Cell = Tes->gridCellArray->GetCell(x, y))
					RenderShadowMapCellTerrain(Cell, ShadowMapType, ShadowData);
		gTerrainBucket = false;
	}
	bool UseInstancing = ShadowsExteriors->UseInstancing && ShadowMapInstancedVertexShader;
	if (UseInstancing) { InstanceGroupIndex.clear(); InstanceGroupCount = 0; }
	// Dynamic-tree composites batch repeated tree meshes through their own instanced shader.
	bool TreeInstancing = MinBlend && TreeWindPass && ShadowsExteriors->UseInstancing && ShadowMapTreeInstancedVertexShader &&
		TheSettingManager->SettingsShadows.Exteriors.InstanceDynamicTrees;
	if (TreeInstancing) { TreeInstanceGroupIndex.clear(); TreeInstanceGroupCount = 0; }

	// Batch instanceable opaque statics; draw everything else immediately.
	for (int i = 0; i < ShadowGeoCount; i++) {
		ShadowGeoItem& Item = ShadowGeoPool[i];
		if (TreeInstancing && AddTreeInstance(i)) continue;
		if (UseInstancing && Item.BaseInstanceable && !(AlphaEnabled && Item.HasAlphaMask)) {
			AddInstance(Item.GeoData, i);
			ProfileCount(Cnt_DirItemsInstanced);
		} else {
			Render(Item.Geo, ShadowData, Item.GeoData ? &Item.World : NULL);
			if (!Item.BaseInstanceable) ProfileCount(Cnt_DirItemsImmNonInst);
			else ProfileCount(Cnt_DirItemsImmAlpha);
		}
	}
	if (UseInstancing) FlushInstanceGroups(ShadowData);
	if (TreeInstancing) FlushTreeInstanceGroups(ShadowData);
	Device->EndScene();
	if (MinBlend) {
		RenderState->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD, RenderStateArgs);
		RenderState->SetRenderState(D3DRS_ALPHABLENDENABLE, 0, RenderStateArgs);
	}
}

// The ortho depth map's only consumers are the precipitation effects (Rain/Snow/SnowAccumulation),
// which sample it for occlusion. Rebuild it only while one of them is still contributing: rain/snow
// intensity ramps (RainData.x / SnowData.x) or the snow-accumulation amount (Params.w), which keeps
// decreasing for a while after snow stops. If both effects are disabled in the INI nothing can ever
// sample the map, so skip unconditionally. Values are maintained in ShaderManager::UpdateConstants;
// reading them here may be one frame stale relative to that update, which is invisible for a depth
// occlusion map across weather ramps.
bool ShadowManager::OrthoNeeded() {
	SettingsMainStruct::EffectsStruct* Effects = &TheSettingManager->SettingsMain.Effects;
	if (!Effects->Precipitations && !Effects->SnowAccumulation) return false;
	if (Effects->Precipitations &&
		(TheShaderManager->ShaderConst.Precipitations.RainData.x > 0.0f ||
		 TheShaderManager->ShaderConst.Precipitations.SnowData.x > 0.0f)) return true;
	if (Effects->SnowAccumulation &&
		TheShaderManager->ShaderConst.SnowAccumulation.Params.w > 0.0f) return true;
	return false;
}

// Horizontal drift per unit of fall height for the ortho map, matching the slant Rain/Snow draw. Rain and
// snow share the one map, so their slants blend by intensity; with neither falling (snow accumulation
// only) the snow slant applies.
static D3DXVECTOR2 GetOrthoShear() {
	const ShaderConstants& Const = TheShaderManager->ShaderConst;
	float Rain = Const.Precipitations.RainData.x;
	float Snow = Const.Precipitations.SnowData.x;
	float Slant = Const.Precipitations.SlantData.y;
	if (Rain + Snow > 0.0f)
		Slant = (Rain * Const.Precipitations.SlantData.x + Snow * Const.Precipitations.SlantData.y) / (Rain + Snow);
	float Drift = Slant * Const.WindData.z;
	return D3DXVECTOR2(Const.WindData.x * Drift, Const.WindData.y * Drift);
}

// Directional sun shadows only make sense in an exterior worldspace with the sun above the
// horizon. ShadowLightDir.z is the sun's vertical component (published by ShaderManager); below a
// small threshold (dusk/dawn/night) there is effectively no sun to cast shadows, so skip the whole
// pass and pay nothing. UsePostProcessing gates on the feature being enabled at all. Interiors
// flagged BehaveLikeExterior are excluded: they have no sky exposure, so the sun casts nothing.
bool ShadowManager::SunShadowNeeded() {
	if (!TheSettingManager->SettingsShadows.Exteriors.UsePostProcessing) return false;
	if (!TheShaderManager->isFullyInitialized) return false;
	if (!Player->GetWorldSpace()) return false;
	return TheShaderManager->ShaderConst.ShadowMap.ShadowLightDir.z > TheSettingManager->SettingsShadows.Exteriors.SunUpThreshold;
}

/// The sun-shadow darkness to show this frame. The weather picks one of three values, so Target steps when the
/// weather changes; a new worldspace has nothing to ease from.
static float EaseDarkness(float Target) {
	static StateTransition<1> Transition;
	static TESWorldSpace* LastWorld = NULL;
	static double LastMs = 0.0;

	double NowMs = TheFrameRateManager->GetPerformance();
	double Seconds = max(0.0, (NowMs - LastMs) / 1000.0);
	LastMs = NowMs;
	TESWorldSpace* World = Player->GetWorldSpace();
	if (World != LastWorld) Transition.Reset();
	LastWorld = World;

	float Values[1] = { Target };
	Transition.Advance(Values, Seconds, TheSettingManager->SettingsShadows.Exteriors.DarknessFadeTime);
	return Values[0];
}

// Exterior shadow pass. Renders two independent, separately-gated things:
//  - Ortho depth map (DoOrtho): sampled by the precipitation effects (Rain/Snow/SnowAccumulation)
//    for occlusion along the wind slant; also publishes ShaderConst.ShadowMap.ShadowCameraToLight[MapOrtho]
//    (-> TESR_ShadowCameraToLightTransformOrtho) via SetupOrthoMapMatrices.
//  - Directional sun maps MapNear/MapFar (DoSun): per-frame directional shadows, applied in image
//    space by ShadowsExteriors.fx, plus the MapSkin per-frame actor overlay (RenderActorOverlay).
// Point-light cube shadows are a separate pass (RenderPointShadows, driven from RenderShadowMaps).
void ShadowManager::RenderExteriorShadows() {
	if (!Player->IsExteriorLike()) return;
	ValleyMist::UpdateMap(TheRenderManager->device);
	bool DoOrtho = OrthoNeeded();
	bool DoSun   = SunShadowNeeded();
	// Published every exterior frame: the apply runs more broadly than this
	// shadow work, and its terminator ramp must switch off with the maps.
	TheShaderManager->ShaderConst.ShadowMap.ShadowBiasAdaptive.w = DoSun ? 1.0f : 0.0f;
	// The fade clock only advances with sun, so end any crossfade on sunless
	// frames rather than resume it against maps from before the gap.
	if (!DoSun) {
		FarTerrainShadow::Disable();
		StaticFadeT = 1.0f;
		Regions[0].PrevValid = Regions[1].PrevValid = false;
		TheShaderManager->ShaderConst.ShadowMap.ShadowFadeData.x = 1.0f;
	}
	if (!DoOrtho && !DoSun) return;
	ScopeTimer profile(Phase_ExtTotal);

	SettingsShadowStruct::ExteriorsStruct* ShadowsExteriors = SelectExteriorShadowSettings();
	D3DXVECTOR4* ShadowData = &TheShaderManager->ShaderConst.Shadow.Data;
	D3DXVECTOR4* OrthoData  = &TheShaderManager->ShaderConst.Shadow.OrthoData;

	CurrentVertex = ShadowMapVertex;
	CurrentPixel  = ShadowMapPixel;

	D3DXVECTOR3 At, SkinAt;
	ComputeExteriorLookAt(At, SkinAt, ShadowsExteriors);

	if (DoOrtho) {
		// Matrices first: collection culls against ShadowMapFrustum[MapOrtho].
		SetupOrthoMapMatrices(ShadowsExteriors, At, GetOrthoShear());

		{ ScopeTimer profileBuild(Phase_BuildGeoItems); BuildExteriorGeoItems(ShadowsExteriors, MapOrtho); }

		RenderShadowMap(MapOrtho, ShadowsExteriors, &At, NULL, ShadowData);

		OrthoData->z = 1.0f / (float)ShadowsExteriors->ShadowMapSize[MapOrtho];
		// Precipitation occlusion bias in normalized ortho depth (the projection
		// spans 2 * FarPlane). Canonical struct: a precision knob, not a tier.
		float OrthoDepthRange = 2.0f * TheSettingManager->SettingsShadows.Exteriors.ShadowMapFarPlane;
		OrthoData->x = OrthoDepthRange > 0.0f ? TheSettingManager->SettingsShadows.Exteriors.OrthoOcclusionBias / OrthoDepthRange : 0.0f;
	}

	if (CurrentCell != Player->parentCell) {
		CurrentCell = Player->parentCell;
		// Rebake through the normal path rather than invalidating, so the outgoing
		// maps survive as the crossfade's source instead of popping.
		ForceRebake = true;
	}

	if (DoSun) {
		D3DXVECTOR4* SunDir = &TheShaderManager->ShaderConst.ShadowMap.ShadowLightDir;
		FarTerrainShadow::Update(TheRenderManager->device);
		// Before any bake, so the bakes and composites in this frame agree on where trees are drawn.
		UpdateDynamicTreeRegions(ShadowsExteriors);
		// Never-baked regions bake at once so they are never sampled unbaked. In
		// steady state, bake whichever due region did not bake last, one per frame.
		if (!ShadowsExteriors->CacheStaticShadows) {
			// Caching disabled: rebake both regions every frame; slower, always fresh.
			BakeStaticRegion(MapNear, ShadowsExteriors, SunDir);
			BakeStaticRegion(MapFar,  ShadowsExteriors, SunDir);
		}
		else {
			if (StaticFadeEnabled()) AdvanceStaticFade();
			if (!Regions[0].Valid || !Regions[1].Valid) {
				// First bake after load: there is no previous state, so nothing to fade from.
				if (!Regions[0].Valid) BakeStaticRegion(MapNear, ShadowsExteriors, SunDir);
				if (!Regions[1].Valid) BakeStaticRegion(MapFar,  ShadowsExteriors, SunDir);
				Regions[0].PrevValid = Regions[1].PrevValid = false;
				StaticFadeT = 1.0f;
				ForceRebake = false;
			}
			else if (ForceRebake && (!StaticFadeEnabled() || StaticFadeT >= 1.0f || LeftStaticRegions(ShadowsExteriors))) {
				// Cell change: both regions rebake together. Waits for a running fade, which it would cut short.
				ForceRebake = false;
				BeginStaticCrossfade();
				BakeStaticRegion(MapNear, ShadowsExteriors, SunDir);
				BakeStaticRegion(MapFar,  ShadowsExteriors, SunDir);
				LastBakedRegion = MapFar; // both baked; harmless which one "last" means here
				SnapStaticFadeIfTeleported(ShadowsExteriors);
			}
			else {
				bool NearDue = RegionNeedsRebake(MapNear);   // the fade gate lives inside; both are false while t < 1
				bool FarDue  = RegionNeedsRebake(MapFar);
				if (NearDue || FarDue) {
					// Prefer the region that did not bake last: near-first starves MapFar once
					// the fade gate narrows its windows, dropping distant shadows mid-travel.
					ShadowMapTypeEnum Pick = (FarDue && (!NearDue || LastBakedRegion == MapNear)) ? MapFar : MapNear;
					BeginStaticCrossfade();
					BakeStaticRegion(Pick, ShadowsExteriors, SunDir);
					LastBakedRegion = Pick;
					SnapStaticFadeIfTeleported(ShadowsExteriors);
				}
			}
			if (TheSettingManager->SettingsShadows.Exteriors.RebakeMovedStatics) RedrawMovedStaticRegions(ShadowsExteriors);
		}

		// After every bake and redraw, so each live map starts from this frame's static depth.
		// The far map's trees may refresh every Nth frame: between composites its live map keeps the
		// last one, which stays valid until a bake, redraw or mode change marks it dirty.
		int FarInterval = TheSettingManager->SettingsShadows.Exteriors.DynamicTreesFarInterval;
		for (int r = 0; r < 2; r++) {
			if (!TreesDynamic[r]) continue;
			if (r == 1 && !TreeCompositeDirty[r] && ++FarTreeFramesSinceComposite < FarInterval) continue;
			CompositeDynamicTrees((ShadowMapTypeEnum)(MapNear + r), ShadowsExteriors);
			TreeCompositeDirty[r] = false;
			if (r == 1) FarTreeFramesSinceComposite = 0;
		}

		RenderActorOverlay(ShadowsExteriors, SunDir);

		// Sample matrices from the current camera; the cached maps may be stale.
		PublishCachedRegionSampleMatrix(MapNear);
		PublishCachedRegionSampleMatrix(MapFar);
		PublishStaticFadeConstants();

		// Under volumetric fog, blend Darkness toward the precipitation tier's by
		// the fog weight; the selected struct still owns the cascade geometry.
		float FogWeight = TheSettingManager->SettingsMain.Effects.VolumetricFog ? TheShaderManager->ShaderConst.VolumetricFog.Data.w : 0.0f;
		ShadowData->y = EaseDarkness(std::lerp(ShadowsExteriors->Darkness, TheSettingManager->SettingsShadows.ExteriorsPrecip.Darkness, FogWeight));
		ShadowData->z = 1.0f / (float)ShadowsExteriors->ShadowMapSize[MapNear];
		ShadowData->w = 1.0f / (float)ShadowsExteriors->ShadowMapSize[MapFar];

		PublishShadowBiasConstants(ShadowsExteriors);
	}
}

// ---------------------------------------------------------------------------------------------
// Point-light shadows (unified interior/exterior). Up to PointLightMax lights each own a shadow
// cube map, baked camera-relative and cached until the slot is dirtied. Interiors and exteriors run
// the identical path, apart from the light count and which ref list is walked.
// ---------------------------------------------------------------------------------------------

void ShadowManager::CollectSceneLights() {
	SceneLights.clear();
	ShadowSceneNode* SceneNode = *(ShadowSceneNode**)kShadowSceneNode;
	if (!SceneNode) return;
	NiTList<ShadowSceneLight>::Entry* Entry = SceneNode->lights.start;
	while (Entry) {
		NiPointLight* Light = Entry->data->sourceLight;
		if (Light && !LightMerge::IsHidden(Light)) {
			int distance = (int)Light->GetDistance(&Player->pos);
			SceneLights.emplace_back(distance, Light);
		}
		Entry = Entry->next;
	}
	// Nearest first; stable, so ties keep scene-graph order.
	std::stable_sort(SceneLights.begin(), SceneLights.end(),
		[](const std::pair<int, NiPointLight*>& a, const std::pair<int, NiPointLight*>& b) { return a.first < b.first; });
}

// Warmup after a cell change: havok settles objects over the first frames, so the per-slot static
// checksum is unstable until then. Rebakes run unconditionally during warmup.
void ShadowManager::UpdateStaticMapsCounter() {
	if (!EnableStaticMaps) {
		if (EnableStaticMapsFrameCount < EnableStaticMapsFrameThreshold)
			EnableStaticMapsFrameCount++;
		else
			EnableStaticMaps = true;
	}
}

bool ShadowManager::PointShadowsNeeded() {
	if (!TheSettingManager->SettingsShadows.Point.Enabled) return false;
	if (!ShadowCubeMapTexture[0] || !ShadowCubeMapDepthSurface) return false; // allocation failed
	if (!Player || !Player->parentCell) return false;
	return true;
}

// A light qualifies for a cube slot if it casts, is not a magic effect light, and its radius is
// within the configured band. Distance is checked by the caller against the (already sorted)
// collection distance.
bool ShadowManager::IsPointLightCandidate(NiPointLight* Light, SettingsShadowStruct::PointStruct* Settings, bool TorchOnBeltEnabled) {
	if (!Light->CastShadows) return false;
	if (IsLightFromMagic(Light)) return false;
	float Radius = LightMerge::OwnRadius(Light);
	if (Radius < Settings->LightRadiusMin || Radius > Settings->LightRadiusMax) return false;
	// With EquipmentMode's torch on the belt, the stowed torch would cast from
	// inside the player's body.
	if (TorchOnBeltEnabled && Light->CanCarry == 2) {
		HighProcessEx* Process = (HighProcessEx*)Player->process;
		if (Process && Process->OnBeltState == HighProcessEx::State::In) return false;
	}
	return true;
}

// Steps every slot's fade weight toward its target: 1 while the slot holds a light, 0 once it loses
// one. Runs before selection so a slot that finished fading out this frame is claimable immediately.
//
// The target deliberately ignores PointLightSlot::Valid. Valid is cleared on every exterior cell
// boundary crossing (see RenderPointShadows), which is a rebake trigger, not a change of occupant --
// fading on it would dip every point shadow to nothing and back each time the player walks across a
// cell line. Fade-IN is instead started explicitly, by SelectPointLights zeroing Intensity at the two
// points where a slot takes a new occupant.
void ShadowManager::AdvancePointFades() {
	double NowMs = TheFrameRateManager->GetPerformance();
	double Delta = NowMs - PointFadeLastMs;
	PointFadeLastMs = NowMs;
	float FadeTime = TheSettingManager->SettingsShadows.Point.FadeTime;
	// Feature off or no elapsed time: snap to the target, so a slot mid-fade can
	// never stall retired-but-visible and hold its slot forever.
	bool Snap = (FadeTime <= 0.0f || Delta <= 0.0);
	float Step = Snap ? 1.0f : (float)(Delta / (1000.0 * (double)FadeTime));

	for (int s = 0; s < PointLightMax; s++) {
		PointLightSlot& Slot = PointSlots[s];
		float Target = Slot.Light ? 1.0f : 0.0f;
		if (Slot.Intensity < Target) {
			Slot.Intensity += Step;
			if (Slot.Intensity > Target) Slot.Intensity = Target;
		}
		else if (Slot.Intensity > Target) {
			Slot.Intensity -= Step;
			if (Slot.Intensity < Target) Slot.Intensity = Target;
		}
		// Only a fully faded-out slot is released for reuse.
		if (!Slot.Light && Slot.Intensity <= 0.0f) {
			Slot.Valid = false;
			Slot.RetiringLight = NULL;
		}
	}
}

// Assigns candidate lights to cube slots with stability: an incumbent keeps its slot as long as it
// is still a candidate (so its cached cube survives), empty slots take the nearest free candidates,
// and an incumbent is only evicted by a candidate substantially nearer than it (hysteresis), which
// stops slot thrash — and the rebake it would cost — when two lights are at similar distance.
//
// Losing a light does not free a slot immediately: the slot RETIRES (Light = NULL, cube frozen and
// still sampled) until AdvancePointFades takes its Intensity to 0. The single rule the whole fade
// rests on is that a slot never changes occupant while its Intensity is above 0 — otherwise a bake
// for the new light would overwrite the cube the old one is still fading out of.
void ShadowManager::SelectPointLights() {
	SettingsShadowStruct::PointStruct* Settings = &TheSettingManager->SettingsShadows.Point;
	SettingsMainStruct::EquipmentModeStruct* EquipmentModeSettings = &TheSettingManager->SettingsMain.EquipmentMode;
	bool TorchOnBeltEnabled = EquipmentModeSettings->Enabled && EquipmentModeSettings->TorchKey != 255;
	int MaxSlots = Player->GetWorldSpace() ? Settings->LightCountExt : Settings->LightCountInt;
	if (MaxSlots > PointLightMax) MaxSlots = PointLightMax;
	while (MaxSlots > 1 && !ShadowCubeMapTexture[MaxSlots - 1]) MaxSlots--;
	if (MaxSlots < 1) MaxSlots = 1;

	CollectSceneLights();

	// Candidates, nearest first; SceneLights is sorted, so stop at the cut.
	const int MaxCandidates = PointLightMax * 2;
	struct Candidate { NiPointLight* Light; float Dist; };
	Candidate Candidates[MaxCandidates];
	bool Taken[MaxCandidates] = { false };
	int CandidateCount = 0;
	for (auto& [Distance, Light] : SceneLights) {
		if ((float)Distance > Settings->MaxDistance) break;
		if (CandidateCount >= MaxCandidates) break;
		if (!IsPointLightCandidate(Light, Settings, TorchOnBeltEnabled)) continue;
		Candidates[CandidateCount].Light = Light;
		Candidates[CandidateCount].Dist = (float)Distance;
		CandidateCount++;
	}
	ProfileCount(Cnt_PointCandidates, CandidateCount);

	// 1. Incumbents still among the candidates keep their slot and cube. Others
	// retire; their light may already be destroyed, so never dereference it.
	for (int s = 0; s < PointLightMax; s++) {
		if (s >= MaxSlots) { PointSlots[s].Light = NULL; continue; }
		NiPointLight* Incumbent = PointSlots[s].Light;
		if (!Incumbent) continue;
		int Found = -1;
		for (int c = 0; c < CandidateCount; c++) {
			if (!Taken[c] && Candidates[c].Light == Incumbent) { Found = c; break; }
		}
		// Retire rather than clear: the frozen cube stays sampled until the fade
		// ends, and a light that returns first reclaims it in step 1b.
		if (Found < 0) { PointSlots[s].Light = NULL; PointSlots[s].RetiringLight = Incumbent; }
		else Taken[Found] = true;
	}

	// 1b. A retiring slot whose light is a candidate again reclaims it, cube
	// and all, instead of fading out and back in. RetiringLight is only compared,
	// never dereferenced.
	for (int s = 0; s < MaxSlots; s++) {
		if (PointSlots[s].Light || !PointSlots[s].RetiringLight) continue;
		for (int c = 0; c < CandidateCount; c++) {
			if (Taken[c] || Candidates[c].Light != PointSlots[s].RetiringLight) continue;
			Taken[c] = true;
			PointSlots[s].Light = Candidates[c].Light;
			PointSlots[s].RetiringLight = NULL;
			break;
		}
	}

	// 2. Fully free slots take the nearest unclaimed candidates.
	for (int s = 0; s < MaxSlots; s++) {
		if (PointSlots[s].Light || PointSlots[s].Intensity > 0.0f) continue;
		for (int c = 0; c < CandidateCount; c++) {
			if (Taken[c]) continue;
			Taken[c] = true;
			PointSlots[s].Light = Candidates[c].Light;
			PointSlots[s].Valid = false;     // new occupant: cube must be baked
			PointSlots[s].Intensity = 0.0f;  // and fade in from nothing
			break;
		}
	}

	// 3. Hysteresis: a clearly nearer candidate retires the farthest incumbent,
	// then claims the slot via step 2 once it has faded out. One retirement at a
	// time, or the waiting candidate would evict every slot.
	bool AnyRetiring = false;
	for (int s = 0; s < PointLightMax; s++)
		if (!PointSlots[s].Light && PointSlots[s].Intensity > 0.0f) { AnyRetiring = true; break; }

	for (int c = 0; !AnyRetiring && c < CandidateCount; c++) {
		if (Taken[c]) continue;
		int Worst = -1;
		float WorstDist = -1.0f;
		for (int s = 0; s < MaxSlots; s++) {
			if (!PointSlots[s].Light) continue;
			float d = PointSlots[s].Light->GetDistance(&Player->pos);
			if (d > WorstDist) { WorstDist = d; Worst = s; }
		}
		if (Worst < 0) break;
		if (Candidates[c].Dist >= WorstDist * PointSlotEvictFactor) break;
		// RetiringLight stays NULL: the evicted light is still a candidate, so step
		// 1b would reclaim the slot at once and the two would trade it forever.
		PointSlots[Worst].Light = NULL;
		break;
	}
}

// Publishes each slot's light position CAMERA-RELATIVE every frame (w = the cube's far plane).
// The apply shader reconstructs camera-relative positions too, so cube sampling needs no matrix —
// a cached cube stays correct as the camera moves because stored radial distance is origin-invariant.
// w == 0 marks an inactive slot for the shader. A retiring slot is NOT inactive: it publishes a real
// far plane from its cached values so its frozen cube keeps being sampled, and fades out through the
// luminance instead — which is what makes the shadow lose depth rather than shrink.
void ShadowManager::PublishPointLightConstants() {
	D3DXVECTOR4* Positions = TheShaderManager->ShaderConst.ShadowMap.ShadowCastLightPosition;
	// One component per slot, indexed as a float array.
	float* Luminance = TheShaderManager->ShaderConst.ShadowMap.ShadowCastLightLuminance[0];
	float* SlotLuminance = TheShaderManager->ShaderConst.ShadowPoint.SlotLuminance[0];
	float* SlotRadius = TheShaderManager->ShaderConst.ShadowPoint.SlotRadius[0];
	// Nothing else reads Diff/Dimmer, and a bad value silently kills point
	// shadows, so log them once per occupant while profiling.
	static NiPointLight* LastLoggedLight[PointLightMax] = { NULL };
	int Active = 0;
	int Shaded = 0;
	for (int s = 0; s < PointLightMax; s++) {
		PointLightSlot& Slot = PointSlots[s];
		NiPointLight* Light = Slot.Light;
		if (!Light) {
			// Retiring: keep publishing the cached values with the fade applied.
			// BakedLightPos tracks the light to within PointLightMoveEpsilon.
			if (Slot.Intensity > 0.0f) {
				Positions[s].x = Slot.BakedLightPos.x - TheRenderManager->CameraPosition.x;
				Positions[s].y = Slot.BakedLightPos.y - TheRenderManager->CameraPosition.y;
				Positions[s].z = Slot.BakedLightPos.z - TheRenderManager->CameraPosition.z;
				Positions[s].w = Slot.LastFarPlane;
				Luminance[s] = Slot.LastLuminance * Slot.Intensity;
				SlotLuminance[s] = Slot.LastLuminance;
				SlotRadius[s] = Slot.LastRadius;
				Shaded++;
			}
			else {
				Positions[s] = D3DXVECTOR4(0.0f, 0.0f, 0.0f, 0.0f);
				Luminance[s] = 0.0f;
				SlotLuminance[s] = 0.0f;
				SlotRadius[s] = 0.0f;
				Slot.ShadedLight = NULL;
			}
			LastLoggedLight[s] = NULL;
			continue;
		}
		NiPoint3 Origin = PointShadowOrigin(Light);
		NiPoint3* LightPos = &Origin;
		// Carried torches use a fixed far plane, to spend the cube's precision near the torch.
		// Their light reaches farther, so its real radius is published separately.
		float FarPlane = Light->CanCarry ? 257.0f + LightMerge::ShadowReach(Light) : Light->Spec.r;
		Positions[s].x = LightPos->x - TheRenderManager->CameraPosition.x;
		Positions[s].y = LightPos->y - TheRenderManager->CameraPosition.y;
		Positions[s].z = LightPos->z - TheRenderManager->CameraPosition.z;
		Positions[s].w = FarPlane;
		// Luma (Rec. 601) of the dimmed diffuse, as the engine lights with it;
		// brightness only, since removing the hue tinted shadows. Cached unfaded so a
		// retiring slot fades from the true brightness.
		Slot.LastFarPlane = FarPlane;
		Slot.LastRadius = Light->Spec.r;
		Slot.LastLuminance = (0.299f * Light->Diff.r + 0.587f * Light->Diff.g + 0.114f * Light->Diff.b) * Light->Dimmer;
		Luminance[s] = Slot.LastLuminance * Slot.Intensity;
		SlotLuminance[s] = Slot.LastLuminance;
		SlotRadius[s] = Slot.LastRadius;
		Slot.ShadedLight = Light;
		if (ProfilingEnabled && LastLoggedLight[s] != Light) {
			LastLoggedLight[s] = Light;
			Logger::Log("[ShadowProfile] point slot %d: Diff=(%.3f, %.3f, %.3f) Dimmer=%.3f Radius=%.1f CanCarry=%d",
				s, Light->Diff.r, Light->Diff.g, Light->Diff.b, Light->Dimmer, Light->Spec.r, (int)Light->CanCarry);
		}
		Active++;
		Shaded++;
	}
	PointSlotsActive = Active;
	PointSlotsShaded = Shaded;
	ProfileCount(Cnt_PointSlotsActive, Active);
	PublishPointBaseLight();
}

// Publishes the scene's light for SceneLightTotal.hlsl: the ambient and directional terms and the
// nearest scene lights that hold no slot. Both shadow applies take each shadow's lost light as a share
// of this total: the point shadow its own light's, the sun shadow only ambient and directional light.
// Runs every frame, point shadows on or off, since the sun shadow needs it either way.
void ShadowManager::PublishPointBaseLight() {
	ShaderConstants::ShadowPointStruct& Point = TheShaderManager->ShaderConst.ShadowPoint;
	Point.BaseLight = D3DXVECTOR4(0.0f, 0.0f, 0.0f, 0.0f);
	Point.DirLight = D3DXVECTOR4(0.0f, 0.0f, 1.0f, 0.0f);
	NiDirectionalLight* DirLight = Tes ? Tes->niDirectionalLight : NULL;
	if (DirLight) {
		// Assumed to feed the shaders' AmbientColor and directional PSLightColor[0] (summed unclamped);
		// UNVERIFIED in-game, so the profile log below records the values per cell.
		Point.BaseLight.x = (0.299f * DirLight->Amb.r + 0.587f * DirLight->Amb.g + 0.114f * DirLight->Amb.b) * DirLight->Dimmer;
		Point.BaseLight.y = (0.299f * DirLight->Diff.r + 0.587f * DirLight->Diff.g + 0.114f * DirLight->Diff.b) * DirLight->Dimmer;
		// m_direction is the direction the light travels.
		D3DXVECTOR3 ToLight(-DirLight->m_direction.x, -DirLight->m_direction.y, -DirLight->m_direction.z);
		float Length = D3DXVec3Length(&ToLight);
		if (Length > 0.0f) Point.DirLight = D3DXVECTOR4(ToLight.x / Length, ToLight.y / Length, ToLight.z / Length, 0.0f);
		if (ProfilingEnabled && Player) {
			static TESObjectCELL* LastLoggedCell = NULL;
			if (LastLoggedCell != Player->parentCell) {
				LastLoggedCell = Player->parentCell;
				Logger::Log("[ShadowProfile] point base light: Amb=(%.3f, %.3f, %.3f) Diff=(%.3f, %.3f, %.3f) Dimmer=%.3f ToLight=(%.2f, %.2f, %.2f)",
					DirLight->Amb.r, DirLight->Amb.g, DirLight->Amb.b, DirLight->Diff.r, DirLight->Diff.g, DirLight->Diff.b,
					DirLight->Dimmer, Point.DirLight.x, Point.DirLight.y, Point.DirLight.z);
			}
		}
	}

	const int FillMax = 8;
	int Fill = 0;
	memset(Point.FillLights, 0, sizeof(Point.FillLights));
	memset(Point.FillLuminance, 0, sizeof(Point.FillLuminance));
	for (auto& [Distance, Light] : SceneLights) {
		if (Fill >= FillMax) break;
		bool InSlot = false;
		for (int s = 0; s < PointLightMax && !InSlot; s++) {
			const PointLightSlot& Slot = PointSlots[s];
			InSlot = (Slot.Light || Slot.Intensity > 0.0f) && Slot.ShadedLight == Light;
		}
		if (InSlot) continue;
		float Radius = Light->Spec.r;
		float Lum = (0.299f * Light->Diff.r + 0.587f * Light->Diff.g + 0.114f * Light->Diff.b) * Light->Dimmer;
		if (Radius <= 0.0f || Lum <= 0.0f) continue;
		NiPoint3* LightPos = &Light->m_worldTransform.pos;
		float* Row = Point.FillLights[Fill / 4].m[Fill % 4];
		Row[0] = LightPos->x - TheRenderManager->CameraPosition.x;
		Row[1] = LightPos->y - TheRenderManager->CameraPosition.y;
		Row[2] = LightPos->z - TheRenderManager->CameraPosition.z;
		Row[3] = Radius;
		((float*)&Point.FillLuminance[Fill / 4])[Fill % 4] = Lum;
		Fill++;
	}

	bool AnySlot = false;
	for (int s = 0; s < PointLightMax; s++)
		if (TheShaderManager->ShaderConst.ShadowMap.ShadowCastLightPosition[s].w > 0.0f) AnySlot = true;
	// Lets the sun shadow skip the point-light sums on frames without any.
	Point.BaseLight.z = (Fill > 0 || AnySlot) ? 1.0f : 0.0f;
}

void ShadowManager::ClearCubeMapNodeLists() {
	for (int i = 0; i < PointLightMax; i++) {
		CubeMapRefMap[i].clear();
		CubeMapActorMap[i].clear();
	}
}

ShadowManager::RefLightInfo ShadowManager::BuildRefLightInfo(TESObjectREFR* Ref) {
	RefLightInfo Info;
	Info.Ref = Ref;
	Info.Node = Ref->GetNode();
	UInt8 TypeID = Ref->baseForm->formType;
	Info.IsActorType = (TypeID >= TESForm::FormType::kFormType_NPC && TypeID <= TESForm::FormType::kFormType_LeveledCreature);
	Info.BoundRadius = Info.Node->GetWorldBoundRadius();
	Info.PoseHash = 0;
	Info.Hashed = false;
	Info.IsPlayer = (Ref->refID == Player->refID);
	return Info;
}

// The ref's contribution to a cube's rebake checksum.
static UInt64 RefLightPoseHash(const ShadowManager::RefLightInfo& Info) {
	if (!Info.IsActorType) return RefPoseHash(Info.Node);
	// Bound centre to whole units only: an idle NPC's breathing jitters it,
	// and its root pose would rebake every cube every frame.
	NiBound* B = Info.Ref->niNode->GetWorldBound();
	return MixHash(MixHash(MixHash(MixHash(0, (UInt64)(uintptr_t)Info.Node),
		(UInt32)(SInt32)floorf(B->Center.x)), (UInt32)(SInt32)floorf(B->Center.y)), (UInt32)(SInt32)floorf(B->Center.z));
}

// Tests one ref against one slot's light and files it under statics or actors. Actors (and any
// carried light) get a wider radius because they move: a caster just outside the strict radius
// can step inside it before the next rebake.
void ShadowManager::ClassifyRefForPointSlot(RefLightInfo& Info, int Slot, UInt64* Checksums) {
	NiPointLight* Light = PointSlots[Slot].Light;
	NiPoint3 Origin = PointShadowOrigin(Light);
	NiPoint3* LightPos = &Origin;
	float FarPlane = TheShaderManager->ShaderConst.ShadowMap.ShadowCastLightPosition[Slot].w;
	float Radius = (Light->CanCarry || Info.IsActorType) ? FarPlane * 1.2f : FarPlane;

	if (Info.Node->GetDistance(LightPos) - Info.BoundRadius > Radius) return;
	if (Info.IsActorType) {
		// The player's carried torch would shadow the player from inside.
		if (Info.IsPlayer && Light->CanCarry) return;
		CubeMapActorMap[Slot].emplace_back(Info.Node);
	}
	else {
		CubeMapRefMap[Slot].emplace_back(Info.Node);
	}
	if (!Info.Hashed) { Info.PoseHash = RefLightPoseHash(Info); Info.Hashed = true; }
	Checksums[Slot] += Info.PoseHash;
}

void ShadowManager::ClassifyCellForPointSlots(TESObjectCELL* Cell, UInt64* Checksums) {
	if (!Cell) return;
	SettingsShadowStruct::PointStruct* Settings = &TheSettingManager->SettingsShadows.Point;
	TList<TESObjectREFR>::Entry* Entry = &Cell->objectList.First;
	while (Entry) {
		if (TESObjectREFR* Ref = GetRef(Entry->item, &Settings->Forms, &Settings->ExcludedForms)) {
			RefLightInfo Info = BuildRefLightInfo(Ref);
			for (int s = 0; s < PointLightMax; s++)
				if (PointSlots[s].Light) ClassifyRefForPointSlot(Info, s, Checksums);
		}
		Entry = Entry->next;
	}
}

// Interiors and exteriors differ here only in which ref list to walk. Everything downstream
// (classification, baking, applying) is identical.
void ShadowManager::BuildPointGeoLists(UInt64* Checksums) {
	ClearCubeMapNodeLists();
	if (Player->GetWorldSpace()) {
		for (UInt32 x = 0; x < *SettingGridsToLoad; x++)
			for (UInt32 y = 0; y < *SettingGridsToLoad; y++)
				ClassifyCellForPointSlots(Tes->gridCellArray->GetCell(x, y), Checksums);
	}
	else {
		ClassifyCellForPointSlots(Player->parentCell, Checksums);
	}
}

// Retiring slots are not classified, so actors under only a fading shadow fall back to the depth-rebuilt
// normal for that fade.
void ShadowManager::AddPointActorRoots() {
	for (int s = 0; s < PointLightMax; s++)
		for (NiNode* Root : CubeMapActorMap[s]) ActorNormalRoots.insert(Root);
	if (NiNode* Node = Player->GetNode()) ActorNormalRoots.insert(Node);
	if (Player->firstPersonNiNode) ActorNormalRoots.insert(Player->firstPersonNiNode);
}

bool ShadowManager::IsActorNormalDraw(NiAVObject* Geometry) {
	if (ActorNormalRoots.empty()) return false;
	NiAVObject* Object = Geometry;
	for (int Hop = 0; Object && Hop < 32; Hop++, Object = Object->m_parent)
		if (ActorNormalRoots.count(Object)) return true;
	return false;
}

void ShadowManager::SetupCubeMapRenderState() {
	IDirect3DDevice9* Device = TheRenderManager->device;
	NiDX9RenderState* RenderState = TheRenderManager->renderState;
	RenderState->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE, RenderStateArgs);
	RenderState->SetRenderState(D3DRS_ZWRITEENABLE, 1, RenderStateArgs);
	RenderState->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE, RenderStateArgs);
	RenderState->SetRenderState(D3DRS_ALPHABLENDENABLE, 0, RenderStateArgs);
	Device->SetViewport(&ShadowCubeMapViewPort);
	RenderState->SetVertexShader(ShadowCubeMapVertexShader, false);
	RenderState->SetPixelShader(ShadowCubeMapPixelShader, false);
}

// Whether Render() would draw Geo as a plain opaque static, so the instanced cube shader (position
// and instance matrix only) reproduces it exactly.
bool ShadowManager::CubeGeoInstanceable(NiGeometry* Geo) {
	NiGeometryBufferData* GeoData = Geo->geomData ? Geo->geomData->BuffData : NULL;
	if (!GeoData || !GeoData->VertexDeclaration || Geo->skinInstance || !Geo->shader) return false;
	if (Geo->m_pcName && !memcmp(Geo->m_pcName, "Torch", 5)) return false;
	if (!Geo->m_parent || (Geo->m_parent->m_pcName && !memcmp(Geo->m_parent->m_pcName, "Leaves", 6))) return false;
	BSShaderProperty* LProp = (BSShaderProperty*)Geo->GetProperty(NiProperty::PropertyType::kType_Lighting);
	if (!LProp || !LProp->IsLightingProperty()) return false;
	if (AlphaEnabled) {
		NiAlphaProperty* AProp = (NiAlphaProperty*)Geo->GetProperty(NiProperty::PropertyType::kType_Alpha);
		if (AProp && (AProp->flags & (NiAlphaProperty::AlphaFlags::ALPHA_BLEND_MASK | NiAlphaProperty::AlphaFlags::TEST_ENABLE_MASK))) return false;
	}
	return true;
}

// Groups CubeMapGeoList's repeated instanceable meshes. A mesh with one copy in the list stays
// ungrouped: no face could batch it.
void ShadowManager::BuildCubeInstanceGroups() {
	CubeGroupIndex.clear();
	CubeGroupCount = 0;
	CubeGeoGroup.assign(CubeMapGeoList.size(), -1);
	for (size_t g = 0; g < CubeMapGeoList.size(); g++) {
		NiGeometry* Geo = CubeMapGeoList[g];
		if (!CubeGeoInstanceable(Geo)) continue;
		NiGeometryBufferData* GeoData = Geo->geomData->BuffData;
		auto it = CubeGroupIndex.find(GeoData);
		int idx;
		if (it == CubeGroupIndex.end()) {
			IDirect3DVertexDeclaration9* Decl = GetInstancedDeclaration(GeoData);
			if (!Decl) continue;
			idx = CubeGroupCount++;
			if ((size_t)idx == CubeGroupPool.size()) CubeGroupPool.emplace_back();
			CubeInstanceGroup& Group = CubeGroupPool[idx];
			Group.GeoData = GeoData;
			Group.First = Geo;
			Group.Decl = Decl;
			Group.Total = 0;
			CubeGroupIndex.emplace(GeoData, idx);
		}
		else idx = it->second;
		CubeGroupPool[idx].Total++;
		CubeGeoGroup[g] = idx;
	}
	for (size_t g = 0; g < CubeGeoGroup.size(); g++)
		if (CubeGeoGroup[g] >= 0 && CubeGroupPool[CubeGeoGroup[g]].Total < 2) CubeGeoGroup[g] = -1;
}

void ShadowManager::DrawCubeFace(D3DXPLANE* Frustum, D3DXVECTOR4* BakeData, bool Instancing) {
	if (!Instancing) {
		for (size_t g = 0; g < CubeMapGeoList.size(); g++)
			if (InFrustum(Frustum, CubeMapGeoList[g])) Render(CubeMapGeoList[g], BakeData, &CubeMapGeoWorld[g]);
		return;
	}

	for (int i = 0; i < CubeGroupCount; i++) CubeGroupPool[i].Visible.clear();
	for (size_t g = 0; g < CubeMapGeoList.size(); g++) {
		if (!InFrustum(Frustum, CubeMapGeoList[g])) continue;
		if (CubeGeoGroup[g] >= 0) CubeGroupPool[CubeGeoGroup[g]].Visible.push_back((int)g);
		else Render(CubeMapGeoList[g], BakeData, &CubeMapGeoWorld[g]);
	}
	UINT MaxGroup = 0;
	for (int i = 0; i < CubeGroupCount; i++) {
		std::vector<int>& Visible = CubeGroupPool[i].Visible;
		if (Visible.size() == 1) Render(CubeMapGeoList[Visible[0]], BakeData, &CubeMapGeoWorld[Visible[0]]);
		else MaxGroup = max(MaxGroup, (UINT)Visible.size());
	}
	if (MaxGroup < 2 || !EnsureInstanceVB(MaxGroup)) {
		for (int i = 0; i < CubeGroupCount; i++) {
			std::vector<int>& Visible = CubeGroupPool[i].Visible;
			if (Visible.size() < 2) continue;
			for (int g : Visible) Render(CubeMapGeoList[g], BakeData, &CubeMapGeoWorld[g]);
		}
		return;
	}

	NiDX9RenderState* RenderState = TheRenderManager->renderState;
	BakeData->x = 0.0f;
	BakeData->y = 0.0f;
	RenderState->SetVertexShader(ShadowCubeMapInstancedVertexShader, false);
	RenderState->SetPixelShader(ShadowCubeMapPixelShader, false);
	ShadowCubeMapInstancedVertex->SetCT();
	ShadowCubeMapPixel->SetCT();
	for (int i = 0; i < CubeGroupCount; i++) {
		CubeInstanceGroup& Group = CubeGroupPool[i];
		if (Group.Visible.size() < 2) continue;
		TheRenderManager->PackGeometryBuffer(Group.GeoData, Group.First->geomData, NULL, Group.First->shader->ShaderDeclaration);
		DrawInstancedGroup(Group.GeoData, Group.Visible, Group.Decl, CubeMapGeoWorld.data(), sizeof(D3DMATRIX));
		ProfileCount(Cnt_CubeInstancedDraws);
		ProfileCount(Cnt_CubeInstancedItems, (UInt32)Group.Visible.size());
	}
	RenderState->SetVertexShader(ShadowCubeMapVertexShader, false);
}

// A caster's shadow fills the cone from the light through its bound, out to the far plane. That cone
// lies inside the hull of a sphere at the caster and one at the far end, each the cone's width there
// plus the caster's radius, so it misses the view if both spheres lie outside one view plane.
bool ShadowManager::CullCubeCastersToView(const D3DXVECTOR3& LightPos, float FarPlane) {
	static const float kSkinnedPadding = 64.0f; // skinned bounds trail the animated pose
	static const float kRigidPadding = 4.0f;
	D3DXPLANE Planes[4];
	if (!BuildViewCullPlanes(Planes)) return false;
	const D3DXVECTOR4& Cam = TheRenderManager->CameraPosition;
	size_t Kept = 0;
	for (size_t g = 0; g < CubeMapGeoList.size(); g++) {
		NiGeometry* Geo = CubeMapGeoList[g];
		NiBound* Bound = Geo->GetWorldBound();
		bool Reaches = true;
		if (Bound) {
			D3DXVECTOR3 C(Bound->Center.x - Cam.x, Bound->Center.y - Cam.y, Bound->Center.z - Cam.z);
			float R = Bound->Radius + (Geo->skinInstance ? kSkinnedPadding : kRigidPadding);
			D3DXVECTOR3 Ray = C - LightPos;
			float DistSq = D3DXVec3LengthSq(&Ray);
			if (DistSq > R * R * 1.1f) {
				float Dist = sqrtf(DistSq);
				float Slope = R / sqrtf(DistSq - R * R); // cone half-width per unit along the ray
				float Far = max(FarPlane, Dist);
				D3DXVECTOR3 End = LightPos + Ray * (Far / Dist);
				float NearWidth = R + Slope * Dist;
				float FarWidth = R + Slope * Far;
				for (int i = 0; i < 4 && Reaches; i++)
					if (D3DXPlaneDotCoord(&Planes[i], &C) < -NearWidth && D3DXPlaneDotCoord(&Planes[i], &End) < -FarWidth) Reaches = false;
			}
		}
		if (Reaches) CubeMapGeoList[Kept++] = Geo;
	}
	ProfileCount(Cnt_CubeCastersKept, (UInt32)Kept);
	ProfileCount(Cnt_CubeCastersCulled, (UInt32)(CubeMapGeoList.size() - Kept));
	bool Culled = Kept < CubeMapGeoList.size();
	CubeMapGeoList.resize(Kept);
	return Culled;
}

// [Point] ActorsEveryFrame: the pose checksum only sees whole-unit moves of an actor's bound and
// misses limbs animating in place, so a cube with an actor in reach is redrawn every frame instead.
bool ShadowManager::PointSlotActorsEveryFrame(int Slot) {
	return TheSettingManager->SettingsShadows.Point.ActorsEveryFrame && !CubeMapActorMap[Slot].empty();
}

// A slot's cached cube is reused unless something it depends on changed.
bool ShadowManager::PointSlotNeedsRebake(int Slot, UInt64 Checksum) {
	PointLightSlot& Slot_ = PointSlots[Slot];
	if (!Slot_.Valid) return true;          // never baked, or reassigned to a different light
	if (Slot_.ViewCulled) return true;      // baked for last frame's view only
	if (!EnableStaticMaps) return true;     // post-cell-change warmup: havok still settling
	if (PointSlotActorsEveryFrame(Slot)) return true;
	NiPoint3 Origin = PointShadowOrigin(Slot_.Light);
	D3DXVECTOR3 Pos(Origin.x, Origin.y, Origin.z);
	// Covers carried torches too: a moving light is simply a moved light.
	D3DXVECTOR3 Moved = Pos - Slot_.BakedLightPos;
	if (D3DXVec3Length(&Moved) > PointLightMoveEpsilon) return true;
	float FarPlane = TheShaderManager->ShaderConst.ShadowMap.ShadowCastLightPosition[Slot].w;
	if (std::fabs(FarPlane - Slot_.BakedFarPlane) > PointLightMoveEpsilon) return true;
	return Checksum != Slot_.Checksum;      // a caster within reach moved
}

// Renders one slot's shadow cube: 6 perspective faces from the light, storing normalized radial
// distance. Statics and actors are drawn together per face so the single shared depth-stencil is
// valid throughout (a separate later actor pass would have lost each face's depth).
void ShadowManager::BakePointCube(int Slot) {
	IDirect3DDevice9* Device = TheRenderManager->device;
	D3DXVECTOR4* BakeData = &TheShaderManager->ShaderConst.ShadowPoint.BakeData;
	D3DXVECTOR4* LightPos = &TheShaderManager->ShaderConst.ShadowMap.ShadowCastLightPosition[Slot];
	ProfileCount(Cnt_PointRebakes);

	// Cube bakes are camera-relative, like the skinned bone path.
	CollectWorldSpace = false;
	CurrentVertex = ShadowCubeMapVertex;
	CurrentPixel = ShadowCubeMapPixel;
	AlphaEnabled = TheSettingManager->SettingsShadows.Point.AlphaEnabled;
	TheShaderManager->ShaderConst.ShadowMap.ShadowCubeMapLightPosition = *LightPos;
	BakeData->z = LightPos->w; // far plane: the PS normalizes distance by this

	// Flatten the scene graph once for all 6 faces, with world matrices
	// precomputed; skinned geometry resolves inside Render().
	CubeMapGeoList.clear();
	for (NiNode* RefNode : CubeMapRefMap[Slot]) CollectCubeMapGeometry(RefNode, CubeMapGeoList);
	for (NiNode* RefNode : CubeMapActorMap[Slot]) CollectCubeMapGeometry(RefNode, CubeMapGeoList);
	// Carried lights and actor cubes rebake every frame anyway, so their cubes can be cut to this frame's view.
	PointSlots[Slot].ViewCulled = TheSettingManager->SettingsShadows.Point.ViewCull
		&& (PointSlots[Slot].Light->CanCarry || PointSlotActorsEveryFrame(Slot))
		&& CullCubeCastersToView(D3DXVECTOR3(LightPos->x, LightPos->y, LightPos->z), LightPos->w);
	CubeMapGeoWorld.resize(CubeMapGeoList.size());
	for (size_t g = 0; g < CubeMapGeoList.size(); g++)
		CreateD3DMatrix(&CubeMapGeoWorld[g], &CubeMapGeoList[g]->m_worldTransform);
	bool Instancing = TheSettingManager->SettingsShadows.Point.UseInstancing && ShadowCubeMapInstancedVertexShader;
	if (Instancing) BuildCubeInstanceGroups();

	D3DXMATRIX Proj, View;
	D3DXMatrixPerspectiveFovRH(&Proj, D3DXToRadian(90.0f), 1.0f, 1.0f, LightPos->w);
	D3DXVECTOR3 Eye(LightPos->x, LightPos->y, LightPos->z);

	for (int Face = 0; Face < 6; Face++) {
		D3DXVECTOR3 At = Eye, Up;
		GetCubeFaceAtUp(Face, At, Up);
		D3DXMatrixLookAtRH(&View, &Eye, &At, &Up);
		TheShaderManager->ShaderConst.ShadowMap.ShadowViewProj = View * Proj;
		Device->SetDepthStencilSurface(ShadowCubeMapDepthSurface);
		Device->SetRenderTarget(0, ShadowCubeMapSurface[Slot][Face]);
		// Clear to 1.0 = nothing occludes out to the far plane.
		Device->Clear(0L, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, D3DXCOLOR(1.0f, 1.0f, 1.0f, 1.0f), 1.0f, 0L);
		if (CubeMapGeoList.empty()) continue;

		D3DXPLANE Frustum[6];
		GetFrustumPlanes(Frustum, &TheShaderManager->ShaderConst.ShadowMap.ShadowViewProj);
		Device->BeginScene();
		SetupCubeMapRenderState();
		DrawCubeFace(Frustum, BakeData, Instancing);
		Device->EndScene();
	}

	// Record what this cube was baked against, to detect staleness.
	NiPoint3 Origin = PointShadowOrigin(PointSlots[Slot].Light);
	PointSlots[Slot].BakedLightPos = D3DXVECTOR3(Origin.x, Origin.y, Origin.z);
	PointSlots[Slot].BakedFarPlane = TheShaderManager->ShaderConst.ShadowMap.ShadowCastLightPosition[Slot].w;
	PointSlots[Slot].Valid = true;
}

void ShadowManager::RenderPointShadows() {
	PointSlotsActive = 0;
	PointSlotsShaded = 0;
	if (!PointShadowsNeeded()) {
		// Publish zeroed slots so nothing keeps shadowing after disabling. Kill
		// fades outright: with no apply running, a retiring slot would never free.
		for (int s = 0; s < PointLightMax; s++) {
			PointSlots[s].Light = NULL;
			PointSlots[s].Valid = false;
			PointSlots[s].Intensity = 0.0f;
			PointSlots[s].RetiringLight = NULL;
			PointSlots[s].ShadedLight = NULL;
			TheShaderManager->ShaderConst.ShadowMap.ShadowCastLightPosition[s] = D3DXVECTOR4(0.0f, 0.0f, 0.0f, 0.0f);
		}
		memset(TheShaderManager->ShaderConst.ShadowMap.ShadowCastLightLuminance, 0, sizeof(TheShaderManager->ShaderConst.ShadowMap.ShadowCastLightLuminance));
		memset(TheShaderManager->ShaderConst.ShadowPoint.SlotLuminance, 0, sizeof(TheShaderManager->ShaderConst.ShadowPoint.SlotLuminance));
		memset(TheShaderManager->ShaderConst.ShadowPoint.SlotRadius, 0, sizeof(TheShaderManager->ShaderConst.ShadowPoint.SlotRadius));
		// Pin the clock so the disabled gap does not snap the first slot to full.
		PointFadeLastMs = TheFrameRateManager->GetPerformance();
		// The sun shadow still spares point light, so every scene light is published as a fill light.
		if (Player && Player->parentCell) CollectSceneLights();
		else SceneLights.clear();
		PublishPointBaseLight();
		return;
	}
	ScopeTimer profile(Phase_PointTotal);

	// A cell change invalidates every cube. Tracked apart from CurrentCell,
	// which belongs to the exterior sun path.
	if (PointCurrentCell != Player->parentCell) {
		PointCurrentCell = Player->parentCell;
		for (int s = 0; s < PointLightMax; s++) {
			PointSlots[s].Valid = false;
			// End retiring slots: their casters left with the old cell.
			if (!PointSlots[s].Light) { PointSlots[s].Intensity = 0.0f; PointSlots[s].RetiringLight = NULL; }
		}
		EnableStaticMapsFrameCount = 0;
		EnableStaticMaps = false;
	}
	UpdateStaticMapsCounter();

	AdvancePointFades();
	SelectPointLights();
	PublishPointLightConstants();

	D3DXVECTOR4* PointData = &TheShaderManager->ShaderConst.ShadowPoint.PointData;
	// [Point] Strength, scaled toward FogStrength under volumetric fog so fogged torch shadows stop
	// reading black.
	float FogWeight = TheSettingManager->SettingsMain.Effects.VolumetricFog ? TheShaderManager->ShaderConst.VolumetricFog.Data.w : 0.0f;
	const SettingsShadowStruct::PointStruct& PointSettings = TheSettingManager->SettingsShadows.Point;
	PointData->x = PointSettings.Strength * std::lerp(1.0f, PointSettings.FogStrength, FogWeight);
	// Unused since darkness became light-derived, but a stale compiled
	// ShadowsPoint.fx still reads .y; 1.0 degrades it to no point shadows.
	PointData->y = 1.0f;
	PointData->z = 1.0f / (float)TheSettingManager->SettingsShadows.Point.ShadowCubeMapSize;
	PointData->w = TheSettingManager->SettingsShadows.Point.Bias;

	if (!PointSlotsActive) return;

	// Classify every loaded ref against every occupied slot each frame: this
	// produces the checksums that decide whether a cube rebakes.
	UInt64 Checksums[PointLightMax] = { 0 };
	{
		ScopeTimer profileClassify(Phase_PointClassify);
		BuildPointGeoLists(Checksums);
		AddPointActorRoots();
	}

	{
		ScopeTimer profileBake(Phase_PointBake);
		gCubeBucket = true;
		for (int s = 0; s < PointLightMax; s++) {
			if (!PointSlots[s].Light) continue;
			if (!PointSlotNeedsRebake(s, Checksums[s])) { ProfileCount(Cnt_CubeLightsCached); continue; }
			BakePointCube(s);
			PointSlots[s].Checksum = Checksums[s];
			ProfileCount(Cnt_CubeLightsDrawn);
		}
		gCubeBucket = false;
	}
}


void ShadowManager::RenderShadowMaps() {
	Global->RenderShadowMaps(); //Window reflections seem to be rendered here
	// Refilled below by the sun skin map and the point-shadow slots, before the main pass reads it.
	ActorNormalRoots.clear();
	static bool OcclusionFlagsLogged = false;
	if (!OcclusionFlagsLogged && OcclusionCullFlagsHeld()) {
		OcclusionFlagsLogged = true;
		Logger::Log("ERROR: Occlusion cull flags held while shadow maps render");
	}

	FrameProfiler::Scope ProfileScope(FrameProfiler::Buck_ShadowMaps);
	AdvanceStitchedStrips();

	IDirect3DDevice9* Device = TheRenderManager->device;
	IDirect3DSurface9* DepthSurface = NULL;

#if defined(OBLIVION)
	// This part "creates" a fake canopy map only one time to avoid random canopy shadows if i forgot to replace a shader.
	// By now i cannot disable the canopy map pass in Oblivion.ini otherwise the game changes the shaders used for the rendering.
	NiRenderedTexture* CanopyMap = *(NiRenderedTexture**)0x00B4310C;
	if (!CanopyMap) {
		NiRenderedTexture* (__cdecl * CreateNiRenderedTexture)(UInt32, UInt32, NiRenderer*, NiTexture::FormatPrefs*) = (NiRenderedTexture * (__cdecl*)(UInt32, UInt32, NiRenderer*, NiTexture::FormatPrefs*))0x0072A9B0;
		void(__cdecl * SetTextureCanopyMap)(NiRenderedTexture*) = (void(__cdecl*)(NiRenderedTexture*))0x00441850;
		NiTexture::FormatPrefs FP = { NiRenderedTexture::PixelLayout::kPixelLayout_TrueColor32, NiRenderedTexture::AlphaFormat::kAlpha_Smooth, NiRenderedTexture::MipMapFlag::kMipMap_Default };
		SetTextureCanopyMap(CreateNiRenderedTexture(1, 1, TheRenderManager, &FP));
	}
#endif

	ShadowProfileFrameBegin();
	Device->GetDepthStencilSurface(&DepthSurface);
	TheRenderManager->SetupSceneCamera();
	{
		ScopeTimer profile(Phase_FrameTotal);
		FrameProfiler::GpuScope ShadowMapsGpu(FrameProfiler::Gpu_ShadowMaps);
		{
			FrameProfiler::GpuScope ExtGpu(FrameProfiler::Gpu_ShadowExt);
			RenderExteriorShadows();
		}
		FrameProfiler::GpuScope PointGpu(FrameProfiler::Gpu_ShadowPoint);
		RenderPointShadows(); // interiors and exteriors
	}
	Device->SetDepthStencilSurface(DepthSurface);
	ShadowProfileFrameEnd();
}


void ShadowManager::ResetIntervals() {
	GameTime = -1;
}


NiPoint3 ShadowManager::PointShadowOrigin(NiPointLight* Light) {
	NiPoint3 Origin;
	if (LightMerge::TruePosition(Light, &Origin)) return Origin;
	return Light->m_worldTransform.pos;
}

bool ShadowManager::IsLightFromMagic(NiPointLight* light) {
	//TODO: a better way to check this
	return light->m_parent && strstr(light->m_parent->m_pcName, "agic") != NULL;
}

void ShadowManager::SetupGeoStreams(NiGeometryBufferData* GeoData) {
	IDirect3DDevice9* Device = TheRenderManager->device;
	NiDX9RenderState* RenderState = TheRenderManager->renderState;
	for (UInt32 i = 0; i < GeoData->StreamCount; i++)
		Device->SetStreamSource(i, GeoData->VBChip[i]->VB, 0, GeoData->VertexStride[i]);
	Device->SetIndices(GeoData->IB);
	if (GeoData->FVF)
		RenderState->SetFVF(GeoData->FVF, false);
	else
		RenderState->SetVertexDeclaration(GeoData->VertexDeclaration, false);
}

static inline void CountShadowDraw() {
	ProfileCount(Cnt_DrawCalls);
	if (gCubeBucket) ProfileCount(Cnt_DrawCallsCube);
	if (gCubeActorBucket) ProfileCount(Cnt_DrawCallsCubeActor);
	if (gTerrainBucket) ProfileCount(Cnt_DirTerrainDraws);
}

void ShadowManager::DrawGeoArrays(NiGeometryBufferData* GeoData, D3DPRIMITIVETYPE PrimitiveType, UINT VertCount) {
	IDirect3DDevice9* Device = TheRenderManager->device;
	if (GeoData->NumArrays > 1 && PrimitiveType == D3DPT_TRIANGLESTRIP && TheSettingManager->SettingsShadows.Exteriors.StitchStrips) {
		if (const StitchedStrip* Stitched = GetStitchedStrip(GeoData, VertCount)) {
			Device->SetIndices(Stitched->IB);
			Device->DrawIndexedPrimitive(D3DPT_TRIANGLESTRIP, GeoData->BaseVertexIndex, 0, VertCount, 0, Stitched->PrimCount);
			CountShadowDraw();
			ProfileCount(Cnt_StitchedDraws);
			ProfileCount(Cnt_StitchedStrips, GeoData->NumArrays);
			return;
		}
		ProfileCount(Cnt_StitchFallbacks);
	}
	int StartIndex = 0;
	for (UInt32 i = 0; i < GeoData->NumArrays; i++) {
		int PrimitiveCount = GeoData->ArrayLengths ? (int)GeoData->ArrayLengths[i] - 2 : GeoData->TriCount;
		Device->DrawIndexedPrimitive(PrimitiveType, GeoData->BaseVertexIndex, 0, VertCount, StartIndex, PrimitiveCount);
		StartIndex += PrimitiveCount + 2;
		CountShadowDraw();
	}
}

namespace {
	const int    StitchBuildsPerFrame = 64;
	const UInt32 StitchEvictFrames    = 600;
	const UInt32 StitchSweepInterval  = 256;
}

// Identity of a mesh's index data, cheap enough to check on every draw: strip count, total length
// and a handful of sampled indices.
static UInt32 StitchSourceKey(const NiGeometryBufferData* GeoData, UInt32 Total) {
	const UInt16* Indices = GeoData->IndexArray;
	UInt32 Hash = (GeoData->NumArrays * 2654435761u) ^ Total;
	for (UInt32 k = 0; k < 8; k++) Hash = (Hash ^ Indices[(UInt64)Total * k / 8]) * 16777619u;
	return Hash ^ Indices[Total - 1];
}

void ShadowManager::AdvanceStitchedStrips() {
	StitchFrame++;
	StitchBuildsLeft = StitchBuildsPerFrame;
	if (StitchFrame % StitchSweepInterval) return;
	for (auto it = StitchedStrips.begin(); it != StitchedStrips.end();) {
		if (StitchFrame - it->second.LastUsedFrame > StitchEvictFrames) {
			if (it->second.IB) it->second.IB->Release();
			it = StitchedStrips.erase(it);
		}
		else ++it;
	}
}

const ShadowManager::StitchedStrip* ShadowManager::GetStitchedStrip(NiGeometryBufferData* GeoData, UINT VertCount) {
	const UInt16* Lengths = GeoData->ArrayLengths;
	const UInt16* Indices = GeoData->IndexArray;
	if (!Lengths || !Indices) return NULL;
	UInt32 Total = 0;
	for (UInt32 i = 0; i < GeoData->NumArrays; i++) Total += Lengths[i];
	if (Total < 3) return NULL;
	UInt32 Key = StitchSourceKey(GeoData, Total);

	auto it = StitchedStrips.find(GeoData);
	if (it != StitchedStrips.end()) {
		StitchedStrip& Cached = it->second;
		if (Cached.SourceIB == GeoData->IB && Cached.SourceIndices == Indices && Cached.SourceKey == Key) {
			Cached.LastUsedFrame = StitchFrame;
			return Cached.IB ? &Cached : NULL;
		}
		if (Cached.IB) Cached.IB->Release();
		StitchedStrips.erase(it);
	}
	if (StitchBuildsLeft <= 0) return NULL;
	StitchBuildsLeft--;
	ProfileCount(Cnt_StitchBuilds);

	// Each join repeats the previous strip's last index and the next strip's first, giving four
	// degenerate triangles the GPU discards. An out-of-range index means the CPU copy does not match
	// what the per-strip draws read, so such a mesh is never stitched.
	StitchedStrip Built = { NULL, GeoData->IB, Indices, Key, 0, StitchFrame };
	std::vector<UInt16>& Out = StitchScratch;
	Out.clear();
	bool Valid = true;
	UInt32 Offset = 0;
	for (UInt32 i = 0; i < GeoData->NumArrays && Valid; i++) {
		const UInt16* Strip = Indices + Offset;
		UInt32 Length = Lengths[i];
		Offset += Length;
		if (Length < 3) continue;
		if (!Out.empty()) { Out.push_back(Out.back()); Out.push_back(Strip[0]); }
		for (UInt32 k = 0; k < Length; k++) {
			if (Strip[k] >= VertCount) { Valid = false; break; }
			Out.push_back(Strip[k]);
		}
	}
	if (Valid && Out.size() >= 3) {
		IDirect3DIndexBuffer9* IB = NULL;
		UINT Bytes = (UINT)(Out.size() * sizeof(UInt16));
		if (SUCCEEDED(TheRenderManager->device->CreateIndexBuffer(Bytes, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &IB, NULL))) {
			void* Data = NULL;
			if (SUCCEEDED(IB->Lock(0, Bytes, &Data, 0))) {
				memcpy(Data, Out.data(), Bytes);
				IB->Unlock();
				Built.IB = IB;
				Built.PrimCount = (UInt32)Out.size() - 2;
			}
			else IB->Release();
		}
	}
	StitchedStrip& Stored = StitchedStrips[GeoData];
	Stored = Built;
	return Stored.IB ? &Stored : NULL;
}

// Look-at target and up vector for each cube face. The sampling convention in the apply shader
// (negating the light-vector Z) is matched to this table — change one and you must change both.
void ShadowManager::GetCubeFaceAtUp(int Face, D3DXVECTOR3& At, D3DXVECTOR3& Up) {
	switch (Face) {
	case D3DCUBEMAP_FACE_POSITIVE_X: At += D3DXVECTOR3( 1.0f,  0.0f,  0.0f); Up = D3DXVECTOR3(0.0f,  1.0f,  0.0f); break;
	case D3DCUBEMAP_FACE_NEGATIVE_X: At += D3DXVECTOR3(-1.0f,  0.0f,  0.0f); Up = D3DXVECTOR3(0.0f,  1.0f,  0.0f); break;
	case D3DCUBEMAP_FACE_POSITIVE_Y: At += D3DXVECTOR3( 0.0f,  1.0f,  0.0f); Up = D3DXVECTOR3(0.0f,  0.0f,  1.0f); break;
	case D3DCUBEMAP_FACE_NEGATIVE_Y: At += D3DXVECTOR3( 0.0f, -1.0f,  0.0f); Up = D3DXVECTOR3(0.0f,  0.0f, -1.0f); break;
	case D3DCUBEMAP_FACE_POSITIVE_Z: At += D3DXVECTOR3( 0.0f,  0.0f, -1.0f); Up = D3DXVECTOR3(0.0f,  1.0f,  0.0f); break;
	case D3DCUBEMAP_FACE_NEGATIVE_Z: At += D3DXVECTOR3( 0.0f,  0.0f,  1.0f); Up = D3DXVECTOR3(0.0f,  1.0f,  0.0f); break;
	}
}

void ShadowManager::SetupSpeedTreeLeafShader(NiGeometry* Geo, D3DXVECTOR4* ShadowData) {
	IDirect3DDevice9* Device = TheRenderManager->device;
	NiDX9RenderState* RenderState = TheRenderManager->renderState;
	NiVector4* RockParams = (NiVector4*)kRockParams;
	NiVector4* RustleParams = (NiVector4*)kRustleParams;
	NiVector4* WindMatrixes = (NiVector4*)kWindMatrixes;
	SpeedTreeLeafShaderProperty* STProp = (SpeedTreeLeafShaderProperty*)Geo->GetProperty(NiProperty::PropertyType::kType_Lighting);
	BSTreeNode* Node = (BSTreeNode*)Geo->m_parent->m_parent;
	NiDX9SourceTextureData* Texture = (NiDX9SourceTextureData*)Node->TreeModel->LeavesTexture->rendererData;
	ShadowData->x = 2.0f;
	Device->SetVertexShaderConstantF(63, (float*)&BillboardRight, 1);
	Device->SetVertexShaderConstantF(64, (float*)&BillboardUp, 1);
	Device->SetVertexShaderConstantF(65, (float*)RockParams, 1);
	Device->SetVertexShaderConstantF(66, (float*)RustleParams, 1);
	Device->SetVertexShaderConstantF(67, (float*)WindMatrixes, 16);
	Device->SetVertexShaderConstantF(83, STProp->leafData->leafBase, 48);
	RenderState->SetTexture(0, Texture->dTexture);
	RenderState->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP, false);
	RenderState->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP, false);
	RenderState->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT, false);
	RenderState->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT, false);
	RenderState->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_POINT, false);
#if defined(OBLIVION)
	SetTreeCollisionConstants(Geo, &Geo->m_worldTransform, TreeWindPass);
#endif
}

// Branch/trunk counterpart of SetupSpeedTreeLeafShader, for geometry carrying a
// SpeedTreeBranchShaderProperty. The stock branch shaders (STB2005 and friends) bend the trunk by
// blending the vertex toward its wind-matrix transform, indexed by BLENDINDICES.y and weighted by
// BLENDINDICES.x; ShadowMap.vso.hlsl reproduces that under TESR_ShadowData.x == 3. Only the matrix
// palette is needed here -- no per-leaf table, no billboard vectors -- so this costs one
// SetVertexShaderConstantF per branch draw.
// It also uploads the tree collision constants, which bend only while compositing dynamic trees.
void ShadowManager::SetupSpeedTreeBranchShader(NiGeometry* Geo, D3DXVECTOR4* ShadowData) {
	ShadowData->x = 3.0f;
	TheRenderManager->device->SetVertexShaderConstantF(67, (float*)kWindMatrixes, 16);
#if defined(OBLIVION)
	SetTreeCollisionConstants(Geo, &Geo->m_worldTransform, TreeWindPass);
#endif
}

void ShadowManager::SetupAlphaTexture(NiGeometry* Geo, BSShaderProperty* LProp, D3DXVECTOR4* ShadowData) {
	// Bark diffuse alpha is a height map, not opacity: testing it would punch holes in the shadow.
	if (*(void**)LProp == VFTSpeedTreeBranchShaderProperty) return;
	NiDX9RenderState* RenderState = TheRenderManager->renderState;
	NiAlphaProperty* AProp = (NiAlphaProperty*)Geo->GetProperty(NiProperty::PropertyType::kType_Alpha);
	if (AProp->flags & NiAlphaProperty::AlphaFlags::ALPHA_BLEND_MASK || AProp->flags & NiAlphaProperty::AlphaFlags::TEST_ENABLE_MASK) {
		if (NiTexture* Texture = *((BSShaderPPLightingProperty*)LProp)->textures[0]) {
			ShadowData->y = 1.0f;
			RenderState->SetTexture(0, Texture->rendererData->dTexture);
			RenderState->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP, false);
			RenderState->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP, false);
			RenderState->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT, false);
			RenderState->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT, false);
			RenderState->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_POINT, false);
		}
	}
}

// Uploads a skin partition's bone palette from c9, 3 registers per bone, in one call: the partition
// picks its bones out of the skin's full palette, so they are gathered first. A partition too big for
// the gather buffer falls back to one call per bone.
static void UploadPartitionBones(IDirect3DDevice9* Device, NiSkinInstance* SkinInstance, NiSkinPartition::Partition* Partition) {
	const int MaxGathered = 64;
	const float* Palette = (const float*)SkinInstance->BoneMatrixes;
	int Bones = Partition->Bones;
	if (Bones <= 0) return;
	if (Bones > MaxGathered) {
		for (int i = 0; i < Bones; i++) {
			UInt16 Index = Partition->pBones ? Partition->pBones[i] : (UInt16)i;
			Device->SetVertexShaderConstantF(9 + i * 3, Palette + Index * 12, 3);
		}
		return;
	}
	float Gathered[MaxGathered * 12];
	for (int i = 0; i < Bones; i++) {
		UInt16 Index = Partition->pBones ? Partition->pBones[i] : (UInt16)i;
		memcpy(Gathered + i * 12, Palette + Index * 12, 12 * sizeof(float));
	}
	Device->SetVertexShaderConstantF(9, Gathered, Bones * 3);
}

void ShadowManager::RenderSkinnedGeo(NiGeometry* Geo, D3DXVECTOR4* ShadowData) {
	IDirect3DDevice9* Device = TheRenderManager->device;
	NiGeometryData* ModelData = Geo->geomData;
	NiSkinInstance* SkinInstance = Geo->skinInstance;
	NiD3DShaderDeclaration* ShaderDeclaration = Geo->shader->ShaderDeclaration;
	NiSkinPartition* SkinPartition = SkinInstance->SkinPartition;
	D3DPRIMITIVETYPE PrimitiveType = (SkinPartition->Partitions[0].Strips == 0) ? D3DPT_TRIANGLELIST : D3DPT_TRIANGLESTRIP;
	ShadowData->x = 1.0f;
	LONGLONG Split = ProfileStamp();
	TheRenderManager->CalculateBoneMatrixes(SkinInstance, &Geo->m_worldTransform);
	if (SkinInstance->SkinToWorldWorldToSkin) memcpy(&TheShaderManager->ShaderConst.ShadowMap.ShadowWorld, SkinInstance->SkinToWorldWorldToSkin, 0x40);
	Split = ProfileSplit(Phase_SkinBones, Split);
	for (UInt32 p = 0; p < SkinPartition->PartitionsCount; p++) {
		NiSkinPartition::Partition* Partition = &SkinPartition->Partitions[p];
		UploadPartitionBones(Device, SkinInstance, Partition);
		NiGeometryBufferData* GeoData = Partition->BuffData;
		Split = ProfileSplit(Phase_SkinSetup, Split);
		TheRenderManager->PackSkinnedGeometryBuffer(GeoData, ModelData, SkinInstance, Partition, ShaderDeclaration);
		Split = ProfileSplit(Phase_SkinPack, Split);
		SetupGeoStreams(GeoData);
		CurrentVertex->SetCT();
		CurrentPixel->SetCT();
		Split = ProfileSplit(Phase_SkinSetup, Split);
		DrawGeoArrays(GeoData, PrimitiveType, Partition->Vertices);
		Split = ProfileSplit(Phase_SkinDraw, Split);
	}
	// CalculateBoneMatrixes stamped FrameID; invalidate it so the later water
	// reflection pass recomputes rather than reusing shadow-pass bones.
	SkinInstance->FrameID = 0xFFFFFFFF;
}


/// Cloudy-class weathers with a sun glare (0-255) below this are overcast. Overcast and fog records stay at
/// 50 or less, sunny ones with clouds start around 90.
static const UInt8 kOvercastMaxSunGlare = 64;

// Three weather-driven darkness tiers (INI [Exteriors] Darkness/DarknessCloudy/DarknessPrecipitation):
// clear is darkest, overcast is lighter, Rainy/Snow is lightest. weatherType is a bitmask (see
// TESWeather::WeatherType), so test with & rather than equality; precipitation takes priority over
// cloudy if a weather record somehow sets both bits. The Cloudy class covers both sunny weather with
// broken clouds and fully overcast or foggy weather, so only a hidden sun (low glare) counts as overcast.
SettingsShadowStruct::ExteriorsStruct* ShadowManager::SelectExteriorShadowSettings() {
	TESWeather* currentWeather = Tes->sky->firstWeather;
	UInt32 weatherType = currentWeather->weatherType;
	if (weatherType & (TESWeather::WeatherType::kType_Rainy | TESWeather::WeatherType::kType_Snow))
		return &TheSettingManager->SettingsShadows.ExteriorsPrecip;
	if ((weatherType & TESWeather::WeatherType::kType_Cloudy) && currentWeather->sunGlare < kOvercastMaxSunGlare)
		return &TheSettingManager->SettingsShadows.ExteriorsAlt;
	return &TheSettingManager->SettingsShadows.Exteriors;
}

void ShadowManager::ComputeExteriorLookAt(D3DXVECTOR3& At, D3DXVECTOR3& SkinAt, SettingsShadowStruct::ExteriorsStruct* ShadowsExteriors) {
	NiNode* PlayerNode = Player->GetNode();
	SkinAt.x = PlayerNode->m_worldTransform.pos.x - TheRenderManager->CameraPosition.x;
	SkinAt.y = PlayerNode->m_worldTransform.pos.y - TheRenderManager->CameraPosition.y;
	SkinAt.z = PlayerNode->m_worldTransform.pos.z - TheRenderManager->CameraPosition.z;
	At.x = LookAtPosition.x - TheRenderManager->CameraPosition.x;
	At.y = LookAtPosition.y - TheRenderManager->CameraPosition.y;
	At.z = LookAtPosition.z - TheRenderManager->CameraPosition.z;
	D3DXVECTOR3 newPos(PlayerNode->m_worldTransform.pos.x, PlayerNode->m_worldTransform.pos.y, PlayerNode->m_worldTransform.pos.z);
	D3DXVECTOR3 Drift = newPos - LookAtPosition;
	if (D3DXVec3Length(&Drift) > ShadowsExteriors->ShadowMapRadius[MapNear] / 2.0f)
		LookAtPosition = newPos;
}


static __declspec(naked) void RenderShadowMapHook() {

	__asm
	{
		pushad
		mov		ecx, TheShadowManager
		call	ShadowManager::RenderShadowMaps
		popad
		jmp		kRenderShadowMapReturn
	}

}

void AddCastShadowFlag(TESObjectREFR* Ref, TESObjectLIGH* Light, NiPointLight* LightPoint) {

	// Unified [Point] settings: torches behave alike in interiors and exteriors.
	SettingsShadowStruct::PointStruct* ShadowSettings = &TheSettingManager->SettingsShadows.Point;
	SettingsMainStruct::EquipmentModeStruct* EquipmentModeSettings = &TheSettingManager->SettingsMain.EquipmentMode;

	if (Light->lightFlags & TESObjectLIGH::LightFlags::kLightFlags_CanCarry) {
		LightPoint->CastShadows = ShadowSettings->TorchesCastShadows;
		LightPoint->CanCarry = 1;
		if (EquipmentModeSettings->Enabled) {
			if (Ref == Player) {
				if (Player->isThirdPerson) {
					if (Player->firstPersonSkinInfo->LightForm == Light) LightPoint->CastShadows = 0;
				}
				else {
					if (Player->ActorSkinInfo->LightForm == NULL && Player->firstPersonSkinInfo->LightForm == Light) LightPoint->CastShadows = 0;
				}
				LightPoint->CanCarry = 2;
			}
		}
	}
	else {
		LightPoint->CastShadows = !(Light->flags & TESForm::FormFlags::kFormFlags_NotCastShadows);
		LightPoint->CanCarry = 0;
	}

}

static __declspec(naked) void AddCastShadowFlagHook() {

	__asm
	{
#if defined(OBLIVION)
		mov     ecx, [esp + 0x158]
		pushad
		push	esi
		push	edi
		push	ecx
		call	AddCastShadowFlag
		pop		ecx
		pop		edi
		pop		esi
		popad
		pop		ecx
		pop		edi
		pop		esi
		pop		ebp
		pop		ebx
#elif defined(NEWVEGAS)
		mov     esi, [ebp + 0x008]
		pushad
		mov		ecx, [ebp - 0x164]
		push	eax
		push	ecx
		push	esi
		call	AddCastShadowFlag
		pop		esi
		pop		ecx
		pop		eax
		popad
		pop		ecx
		pop		esi
		mov     ecx, [ebp - 0x34]
#endif
		jmp		kAddCastShadowFlagReturn
	}

}

#if defined(NEWVEGAS)
void LeavesNodeName(BSTreeNode* TreeNode) {

	TreeNode->m_children.data[1]->SetName("Leaves");

}

static __declspec(naked) void LeavesNodeNameHook() {

	__asm
	{
		pushad
		push	eax
		call	LeavesNodeName
		pop		eax
		popad
		jmp		kLeavesNodeNameReturn
	}

}
#endif

void CreateShadowsHook() {

	WriteRelJump(kRenderShadowMapHook, (UInt32)RenderShadowMapHook);
	WriteRelJump(kAddCastShadowFlagHook, (UInt32)AddCastShadowFlagHook);

#if defined(NEWVEGAS)
	WriteRelJump(kLeavesNodeName, (UInt32)LeavesNodeNameHook);
#elif defined(OBLIVION)
	// This part "disables" the canopy map pass but values are anyway passed to the shaders (they are not used when OR shadows).
	// By now i cannot disable the canopy map pass in Oblivion.ini otherwise the game changes the shaders used for the rendering.
	WriteRelJump(0x0040D637, 0x0040D655); //Avoid tree canopy shadows rendering
	WriteRelJump(0x004425F7, 0x00442621); //Skip canopy map deinitialization (the game disposes/recreates the map every cell changed)
	WriteRelJump(0x004446FB, 0x00444723); //Skip canopy map deinitialization (the game disposes/recreates the map every cell changed)
	WriteRelJump(0x00444CCF, 0x00444CF9); //Skip canopy map deinitialization (the game disposes/recreates the map every cell changed)
	WriteRelJump(0x0055F5C9, 0x0055F5ED); //Skip canopy map deinitialization (the game disposes/recreates the map every cell changed)
#endif
}

void EditorCastShadowFlag(HWND Window, TESForm* Form) {

	if (Window && Form) {
		SetDlgItemTextA(Window, 0x697, "Does Not Cast Shadows");
		SetWindowPos(GetDlgItem(Window, 0x697), HWND_BOTTOM, 0, 0, 140, 15, SWP_NOMOVE | SWP_NOZORDER);
	}

}

static __declspec(naked) void EditorCastShadowFlagHook() {

	__asm
	{
		pushad
		push	eax
		push	edi
		call	EditorCastShadowFlag
		pop		edi
		pop		eax
		popad
		jmp		kEditorCastShadowFlagReturn
	}

}

void CreateEditorShadowsHook() {

	WriteRelJump(kEditorCastShadowFlagHook, (UInt32)EditorCastShadowFlagHook);

}
#elif defined(SKYRIM)
ShadowManager::ShadowManager() {

	Logger::Log("Starting the shadows manager...");
	TheShadowManager = this;

}
#endif