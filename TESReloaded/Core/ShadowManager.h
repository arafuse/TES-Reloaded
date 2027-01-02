#pragma once
#include <array>
#include <list>
#include <vector>
#include <map>
#include <unordered_map>
#include <unordered_set>

class ShadowManager { // Never disposed
public:
	ShadowManager();

	enum ShadowMapTypeEnum {
		MapNear		= 0,
		MapFar		= 1,
		MapOrtho	= 2,
		MapSkin     = 3,
	};
	// Compile-time cap on simultaneous shadow-casting point lights.
	// [Point] LightCountInt and LightCountExt can lower the active count at runtime but never exceed this.
	static const int PointLightMax = PointShadowLightMax;
	enum PlaneEnum {
		PlaneNear	= 0,
		PlaneFar	= 1,
		PlaneLeft	= 2,
		PlaneRight	= 3,
		PlaneTop	= 4,
		PlaneBottom	= 5,
	};

	// Per-ref data needed when classifying a ref against each point light. Computed once per
	// ref (independent of the light) so the per-light loop only does the distance test. The pose
	// hash is filled on the first light the ref reaches: most loaded refs reach none.
	struct RefLightInfo {
		TESObjectREFR*	Ref;
		NiNode*	Node;
		UInt64	PoseHash;	// RefPoseHash for statics; floored bound centre for actors
		float	BoundRadius;
		bool	IsActorType;
		bool	IsPlayer;
		bool	Hashed;		// PoseHash is valid
	};

	void					CreateD3DMatrix(D3DMATRIX* Matrix, NiTransform* Transform);
	void					CreateD3DMatrixWorld(D3DMATRIX* Matrix, NiTransform* Transform);
	void					GetShadowFrustum(ShadowMapTypeEnum ShadowMapType, D3DMATRIX* Matrix);
	bool					InShadowFrustum(ShadowMapTypeEnum ShadowMapType, NiAVObject* Object);
	// Frustum test on a precomputed bound center+radius, already in the map's space (no
	// GetWorldBound / base subtraction; done once at collection). Used for ref roots and leaves.
	bool					SphereInShadowFrustum(ShadowMapTypeEnum ShadowMapType, const D3DXVECTOR3& Center, float Radius);
	void					GetFrustumPlanes(D3DXPLANE* Frustum, D3DXMATRIX* Matrix);
	bool					InFrustum(D3DXPLANE* Frustum, NiGeometry* Geo);
	TESObjectREFR*			GetRef(TESObjectREFR* Ref, SettingsShadowStruct::FormsStruct* Forms, SettingsShadowStruct::ExcludedFormsList* ExcludedForms);
	void					AddInstance(NiGeometryBufferData* GeoData, int ItemIndex);
	IDirect3DVertexDeclaration9* GetInstancedDeclaration(NiGeometryBufferData* GeoData);
	bool					EnsureInstanceVB(UINT InstanceCount);
	/// Draws ItemIdx's copies of GeoData in one instanced call. Item i's world matrix is read from
	/// WorldBase + ItemIdx[i] * WorldStride bytes, so any array of items carrying a D3DMATRIX works.
	void					DrawInstancedGroup(NiGeometryBufferData* GeoData, const std::vector<int>& ItemIdx, IDirect3DVertexDeclaration9* Decl, const D3DMATRIX* WorldBase, size_t WorldStride);
	void					FlushInstanceGroups(D3DXVECTOR4* ShadowData);
	void					CollectCellGeo(TESObjectCELL* Cell, SettingsShadowStruct::FormsStruct* Forms, SettingsShadowStruct::ExcludedFormsList* ExcludedForms, bool HasWater, ShadowMapTypeEnum ShadowMapType);
	void					CollectCubeMapGeometry(NiAVObject* Object, std::vector<NiGeometry*>& Out);
	void					RenderTerrain(NiAVObject* Object, ShadowMapTypeEnum ShadowMapType, D3DXVECTOR4* ShadowData);
	void					Render(NiGeometry* Geo, D3DXVECTOR4* ShadowData, const D3DMATRIX* PrecomputedWorld = NULL);
	// Draws the collected ShadowGeoPool into a map. Target defaults to the map's live surface. MinBlend
	// draws over the target's existing contents, keeping the depth nearer the light, instead of clearing
	// it and depth-testing.
	void					RenderShadowMap(ShadowMapTypeEnum ShadowMapType, SettingsShadowStruct::ExteriorsStruct* ShadowsExteriors, D3DXVECTOR3* At, D3DXVECTOR4* SunDir, D3DXVECTOR4* ShadowData, bool SkipTerrain = false, IDirect3DSurface9* Target = NULL, bool MinBlend = false);
	void					RenderExteriorShadows();
	bool					OrthoNeeded();
	bool					SunShadowNeeded();
	// --- Point-light cube shadows (unified interior/exterior) ---
	void					RenderPointShadows();
	bool					PointShadowsNeeded();
	bool					IsPointLightCandidate(NiPointLight* Light, SettingsShadowStruct::PointStruct* Settings, bool TorchOnBeltEnabled);
	void					AdvancePointFades();
	void					SelectPointLights();
	void					PublishPointLightConstants();
	/// Publishes the ambient, directional and unslotted scene light the point-shadow apply divides by.
	void					PublishPointBaseLight();
	void					BuildPointGeoLists(UInt64* Checksums);
	/// Adds this frame's per-slot point-shadow actor casters plus the player to ActorNormalRoots.
	void					AddPointActorRoots();
	/// Whether a draw's geometry belongs to an actor whose base pass should write its smooth normal: one a
	/// point shadow can reach, or one in this frame's sun skin map. Walks up its parents to
	/// an ActorNormalRoots entry. Main thread, per draw.
	bool					IsActorNormalDraw(NiAVObject* Geometry);
	void					ClassifyCellForPointSlots(TESObjectCELL* Cell, UInt64* Checksums);
	void					ClassifyRefForPointSlot(RefLightInfo& Info, int Slot, UInt64* Checksums);
	/// Whether [Point] ActorsEveryFrame forces this occupied slot's cube to rebake this frame: true while
	/// an actor is in its reach. Valid after BuildPointGeoLists.
	bool					PointSlotActorsEveryFrame(int Slot);
	bool					PointSlotNeedsRebake(int Slot, UInt64 Checksum);
	void					BakePointCube(int Slot);
	void					RenderShadowMaps();
	void					ResetIntervals();
	bool					IsLightFromMagic(NiPointLight* Light);
	/// Where a light's point shadow is cast from: a merged cluster leader's real torch, not the
	/// cluster centre the light itself sits at this frame (LightMerge).
	NiPoint3				PointShadowOrigin(NiPointLight* Light);

	// --- Helpers ---
	void					SetupGeoStreams(NiGeometryBufferData* GeoData);
	void					DrawGeoArrays(NiGeometryBufferData* GeoData, D3DPRIMITIVETYPE PrimitiveType, UINT VertCount);
	void					GetCubeFaceAtUp(int Face, D3DXVECTOR3& At, D3DXVECTOR3& Up);
	void					SetupSpeedTreeLeafShader(NiGeometry* Geo, D3DXVECTOR4* ShadowData);
	void					SetupSpeedTreeBranchShader(NiGeometry* Geo, D3DXVECTOR4* ShadowData);
	void					SetupAlphaTexture(NiGeometry* Geo, BSShaderProperty* LProp, D3DXVECTOR4* ShadowData);
	void					RenderSkinnedGeo(NiGeometry* Geo, D3DXVECTOR4* ShadowData);
	void					SetupShadowMapMatrices(ShadowMapTypeEnum ShadowMapType, SettingsShadowStruct::ExteriorsStruct* ShadowsExteriors, D3DXVECTOR3* At, D3DXVECTOR4* ShadowLightDir);
	/// Publishes the precipitation occlusion map's projection: top-down over At, sheared so each point
	/// lands where precipitation passing through it falls (Shear = horizontal drift per unit of height).
	/// The texel grid stays world-aligned whatever the wind, and is exactly vertical with no wind.
	void					SetupOrthoMapMatrices(SettingsShadowStruct::ExteriorsStruct* ShadowsExteriors, const D3DXVECTOR3& At, const D3DXVECTOR2& Shear);
	void					SetupCachedRegionMatrices(ShadowMapTypeEnum ShadowMapType, SettingsShadowStruct::ExteriorsStruct* ShadowsExteriors, D3DXVECTOR4* SunDir, const D3DXVECTOR3& Anchor);
	// Publishes a cached region's anchor-relative projection for drawing into it (ShadowViewProj, culling
	// frustum, leaf billboard vectors, CollectAnchor) without touching the region's bake state.
	D3DXMATRIX				ApplyRegionProjection(ShadowMapTypeEnum ShadowMapType, SettingsShadowStruct::ExteriorsStruct* ShadowsExteriors, D3DXVECTOR4* SunDir, const D3DXVECTOR3& Anchor);
	void					UpdateDynamicTreeRegions(SettingsShadowStruct::ExteriorsStruct* S);
	void					CompositeDynamicTrees(ShadowMapTypeEnum ShadowMapType, SettingsShadowStruct::ExteriorsStruct* S);
	void					PublishCachedRegionSampleMatrix(ShadowMapTypeEnum ShadowMapType);
	bool					RegionNeedsRebake(ShadowMapTypeEnum ShadowMapType);
	void					BakeStaticRegion(ShadowMapTypeEnum ShadowMapType, SettingsShadowStruct::ExteriorsStruct* S, D3DXVECTOR4* SunDir);
	void					DrawStaticRegion(ShadowMapTypeEnum ShadowMapType, SettingsShadowStruct::ExteriorsStruct* S, D3DXVECTOR4* SunDir);
	void					RedrawStaticRegionInPlace(ShadowMapTypeEnum ShadowMapType, SettingsShadowStruct::ExteriorsStruct* S);
	void					ComputeStaticFingerprints(SettingsShadowStruct::ExteriorsStruct* S, UInt64* Out);
	void					RedrawMovedStaticRegions(SettingsShadowStruct::ExteriorsStruct* S);
	void					RenderActorOverlay(SettingsShadowStruct::ExteriorsStruct* S, D3DXVECTOR4* SunDir);
	void					PublishSkinBounds(SettingsShadowStruct::ExteriorsStruct* S);
	/// Sets up the overlay's camera-side caster cull for this frame (see OverlayCasterMatters).
	void					SetupOverlayViewCull(SettingsShadowStruct::ExteriorsStruct* S, const D3DXVECTOR4* SunDir);
	/// Whether a camera-relative caster sphere's shadow can land on anything the overlay is read for:
	/// the camera's view, or the player (the sun-shadow probe).
	bool					OverlayCasterMatters(const D3DXVECTOR3& Center, float Radius) const;
	void					RenderShadowMapCellTerrain(TESObjectCELL* Cell, ShadowMapTypeEnum ShadowMapType, D3DXVECTOR4* ShadowData);
	void					BuildExteriorGeoItems(SettingsShadowStruct::ExteriorsStruct* ShadowsExteriors, ShadowMapTypeEnum ShadowMapType);
	void					CollectExteriorGeo(NiAVObject* Object, bool HasWater, ShadowMapTypeEnum ShadowMapType, bool IsActorRef, bool IsTreeRef);
	void					SetupCubeMapRenderState();
	RefLightInfo			BuildRefLightInfo(TESObjectREFR* Ref);
	void					ClearCubeMapNodeLists();
	SettingsShadowStruct::ExteriorsStruct* SelectExteriorShadowSettings();
	void					ComputeExteriorLookAt(D3DXVECTOR3& At, D3DXVECTOR3& SkinAt, SettingsShadowStruct::ExteriorsStruct* ShadowsExteriors);
	void					UpdateStaticMapsCounter();
	void					InitShadowBiasConstants();
	void					PublishShadowBiasConstants(SettingsShadowStruct::ExteriorsStruct* Selected);
	void					LoadShadowShaders(IDirect3DDevice9* Device);
	void					CreateShadowMapSurfaces(IDirect3DDevice9* Device, SettingsShadowStruct::ExteriorsStruct* ShadowsExteriors);
	void					CreateCubeMapSurfaces(IDirect3DDevice9* Device, UINT CubeMapSize);
	void					CollectSceneLights();

	IDirect3DTexture9*		ShadowMapTexture[4];
	IDirect3DSurface9*		ShadowMapSurface[4];
	IDirect3DSurface9*		ShadowMapDepthSurface[4];
	// --- Static-map crossfade ([Exteriors] FadeTime) ---------------------------------------------
	// Copies of the cached Near/Far maps as they stood before the current bake, so the apply shader
	// can crossfade the two shadow terms instead of switching between them in one frame. Indexed
	// [0] = MapNear, [1] = MapFar. Same format and size as the map each shadows; no depth-stencil,
	// because these are only ever a StretchRect destination and a sampler source.
	IDirect3DTexture9*		ShadowMapTexturePrev[2];
	IDirect3DSurface9*		ShadowMapSurfacePrev[2];
	// True only when the feature is configured on AND both copies actually allocated.
	bool					StaticFadeReady;
	bool					StaticFadeEnabled() const { return StaticFadeReady; }
	// Crossfade progress, 0..1; 1 = none in flight. ONE clock for the PAIR of regions, not one each:
	// the apply's near->far fallback is per-pixel, so a receiver outside the near box reads the far
	// map. Independent clocks would let a pixel mix a fresh near term with a half-faded far term
	// across the cascade boundary, which shows up as a seam.
	float					StaticFadeT;
	double					StaticFadeLastMs;	// FrameRateManager::GetPerformance() at last advance
	// Set when something outside the drift/sun heuristics requires a rebake (currently a cell
	// change). Bypasses the fade gate but still goes through the crossfade.
	bool					ForceRebake;
	// Which region baked last, so the steady-state picker below can alternate rather than run
	// near-first. Near-first starves MapFar once the fade gate collapses its evaluation window to
	// one frame per FadeTime: sustained movement keeps near due on exactly that frame, so far is
	// never picked and its anchor goes stale. Seeded to MapFar in the constructor so near gets the
	// first pick, matching the pre-fade behaviour's implicit near-first bias on the very first rebake.
	ShadowMapTypeEnum		LastBakedRegion;

	void					AdvanceStaticFade();
	void					BeginStaticCrossfade();
	void					SnapStaticFadeIfTeleported(SettingsShadowStruct::ExteriorsStruct* S);
	/// Whether the look-at has left the area of either static map, as after a teleport.
	bool					LeftStaticRegions(SettingsShadowStruct::ExteriorsStruct* S);
	void					PublishStaticFadeConstants();
	ShaderRecord*			ShadowMapVertex;
	ShaderRecord*			ShadowMapPixel;
	IDirect3DVertexShader9* ShadowMapVertexShader;
	IDirect3DPixelShader9*  ShadowMapPixelShader;

	// Hardware instancing for repeated opaque statics in the exterior directional passes.
	ShaderRecord*			ShadowMapInstancedVertex;
	IDirect3DVertexShader9* ShadowMapInstancedVertexShader;
	ShaderRecord*			ShadowMapTreeInstancedVertex;		// dynamic-tree composites; NULL handle = per-tree draws
	IDirect3DVertexShader9* ShadowMapTreeInstancedVertexShader;
	IDirect3DVertexBuffer9* InstanceVB;			// dynamic per-instance world-matrix stream
	UINT					InstanceVBCapacity;	// capacity in instances
	std::unordered_map<IDirect3DVertexDeclaration9*, IDirect3DVertexDeclaration9*> InstancedDeclCache;
	// Per-mesh instance groups, pooled so the inner vectors keep their capacity across passes:
	// only the index map and active count are reset each pass; InstancePool grows but is reused.
	// Decl is the instanced vertex declaration for GeoData, resolved once when the group is
	// created (NULL if the buffer can't be instanced) so the flush passes don't re-look-it-up.
	// ItemIdx indexes into ShadowGeoPool (stable across passes) so both the instanced draw and
	// the small-group fallback reuse the precomputed world matrices.
	struct InstanceGroup { NiGeometryBufferData* GeoData; IDirect3DVertexDeclaration9* Decl; std::vector<int> ItemIdx; };
	std::vector<InstanceGroup> InstancePool;
	std::unordered_map<NiGeometryBufferData*, int> InstanceGroupIndex;
	int						InstanceGroupCount;
	// Dynamic-tree composite batches: one per tree mesh, plus its leaf table and texture for leaves,
	// since those are what the leaf path uploads per draw. First is the item whose properties set up
	// the group's constants.
	struct TreeInstanceGroup { NiGeometry* First; NiGeometryBufferData* GeoData; bool Leaf; IDirect3DVertexDeclaration9* Decl; std::vector<int> ItemIdx; };
	std::vector<TreeInstanceGroup> TreeInstancePool;
	std::map<std::array<const void*, 3>, int> TreeInstanceGroupIndex;
	int						TreeInstanceGroupCount;
	bool					AddTreeInstance(int ItemIndex);
	void					FlushTreeInstanceGroups(D3DXVECTOR4* ShadowData);
	// A multi-strip mesh's strips joined into one by degenerate triangles, so a shadow pass draws it
	// in one call instead of one per strip. Every shadow pass draws with culling off, so the joins'
	// winding flips are harmless. IB = NULL marks a mesh that cannot be stitched.
	struct StitchedStrip {
		IDirect3DIndexBuffer9*	IB;
		IDirect3DIndexBuffer9*	SourceIB;		// SourceIB, SourceIndices and SourceKey catch a freed
		const UInt16*			SourceIndices;	// mesh whose buffer address is reused by another
		UInt32					SourceKey;
		UInt32					PrimCount;
		UInt32					LastUsedFrame;
	};
	std::unordered_map<NiGeometryBufferData*, StitchedStrip> StitchedStrips;
	std::vector<UInt16>		StitchScratch;
	UInt32					StitchFrame;
	int						StitchBuildsLeft;	// builds allowed this frame, so a new area cannot hitch
	/// The stitched strip for GeoData's strips, building it from the buffer's CPU index copy on
	/// first use. NULL means draw strip by strip: unstitchable, or this frame's build budget is spent.
	const StitchedStrip*	GetStitchedStrip(NiGeometryBufferData* GeoData, UINT VertCount);
	/// Once per frame: resets the build budget and periodically frees strips no pass has drawn lately.
	void					AdvanceStitchedStrips();
	D3DVIEWPORT9			ShadowMapViewPort[4];
	D3DXPLANE				ShadowMapFrustum[4][6];
	NiVector4				BillboardRight;
	NiVector4				BillboardUp;

	// Cached directional regions (MapNear, MapFar). The static depth in each map is baked in
	// world space around a snapped anchor and reused across frames; only the per-frame sample
	// matrix (below) follows the camera.
	struct CachedRegion {
		D3DXMATRIX  BakedViewProj;   // world->light-clip used at last bake; apply samples via this
		D3DXVECTOR3 AnchorPos;       // snapped world center the map was baked around
		D3DXVECTOR4 BakedSunDir;     // sun direction at last bake
		bool        Valid;           // false => force rebake
		// The bake this region held before the current one, kept as the crossfade's source. Only
		// meaningful while StaticFadeT < 1; PrevValid is false when there is nothing to fade from.
		D3DXMATRIX  PrevBakedViewProj;
		D3DXVECTOR3 PrevAnchorPos;
		bool        PrevValid;
		// Order-independent sum of RefPoseHash over the statics this region's bake draws, so a
		// script-moved, rotated, added, removed or disabled static is caught without per-ref storage.
		// FingerprintStale marks a bake whose fingerprint has not been taken yet.
		UInt64      Fingerprint;
		bool        FingerprintStale;
	};
	CachedRegion			Regions[2];         // [0]=MapNear, [1]=MapFar

	// --- Dynamic trees ([Exteriors] DynamicTrees / DynamicTreesFar) ---------------------------------
	// A region whose trees are dynamic bakes its statics into StaticMapSurface instead of its live map.
	// Each frame CompositeDynamicTrees copies that bake into the live map and min-blends the trees over it
	// in their current wind pose, so every consumer of the live map sees moving trees with no extra
	// samplers. NULL when the region's setting is off or the device cannot blend R32F.
	IDirect3DTexture9*		StaticMapTexture[2];
	IDirect3DSurface9*		StaticMapSurface[2];
	// Latched once per sun frame by UpdateDynamicTreeRegions; a change invalidates the region, because
	// its existing bake was drawn with the other tree mode.
	bool					TreesDynamic[2];
	// The live map's last composite no longer matches its bake or projection, so the next frame must
	// composite even when DynamicTreesFarInterval would skip it. Set by every bake, redraw and mode change.
	bool					TreeCompositeDirty[2];
	int						FarTreeFramesSinceComposite;

	//-------SHADOW CUBE MAP--------

	// Per-slot state for the point-light shadow cubes. A slot owns one cube map; its contents
	// are baked camera-relative and cached until the slot is dirtied (light reassigned/moved,
	// contributing refs moved, or cell change). Light pointers are only valid for the frame
	// they were collected — validate membership in SceneLights before dereferencing.
	struct PointLightSlot {
		NiPointLight*	Light;			// NULL = slot empty, or retiring if Intensity > 0
		D3DXVECTOR3		BakedLightPos;	// world-space light position at last bake
		float			BakedFarPlane;	// far plane the depths were normalized by (a merged torch group widens it)
		UInt64			Checksum;		// sum of in-radius refs' RefLightInfo::PoseHash at last bake
		bool			Valid;			// false => cube must be (re)baked
		bool			ViewCulled;		// last bake left out casters the camera could not see: valid for that frame only
		// --- Fade ([Point] FadeTime) ---
		// Weight the published luminance is scaled by, 0..1. Ramps to 1 while the slot holds a light
		// and to 0 once it loses one; the shader's darkness term is proportional to luminance, so this
		// fades the shadow's depth rather than its shape. A slot with Light == NULL and Intensity > 0
		// is RETIRING: its light pointer is gone (possibly already destroyed) but its cube is frozen
		// and still sampled, so nothing may rebake it or claim the slot until Intensity reaches 0.
		float			Intensity;
		// Last values published while a light occupied the slot, so a retiring slot can keep
		// publishing after the NiPointLight is unsafe to dereference.
		float			LastFarPlane;
		float			LastRadius;		// the light's own radius, which LastFarPlane falls short of for a carried torch
		float			LastLuminance;
		// The light this slot is retiring, as an OPAQUE IDENTITY TOKEN. Never dereferenced — it may
		// already dangle, which is why Light itself is nulled — and only ever compared against
		// pointers in the current frame's candidate set, which are live by construction. Lets a light
		// that flickers across the distance cut reclaim its slot and cube instead of fading fully out
		// and rebaking. NULL when the slot is not retiring.
		NiPointLight*	RetiringLight;
		// The light whose shadow this slot draws, as an opaque identity token: set while a light holds
		// the slot and kept while it retires (eviction leaves RetiringLight NULL). Never dereferenced;
		// only compared against live scene lights, so the slot's light is not also published as a fill light.
		NiPointLight*	ShadedLight;
	};
	PointLightSlot			PointSlots[PointLightMax];
	int						PointSlotsActive;	// slots holding a light after this frame's selection
	// Slots the apply shader must still cover: PointSlotsActive plus any retiring slot. The apply is
	// gated on this rather than on PointSlotsActive, because the last light going away drops that to
	// zero — which would switch the shader off mid-fade and pop the shadow out, the exact thing the
	// fade exists to prevent. The classify/bake work stays gated on PointSlotsActive: a retiring slot
	// needs its cube sampled, never rebuilt.
	int						PointSlotsShaded;
	double					PointFadeLastMs;	// FrameRateManager::GetPerformance() at last fade advance
	TESObjectCELL*			PointCurrentCell;	// cell tracked by the point path (CurrentCell is the sun path's)
	// A candidate must be this much nearer than an incumbent to take its slot. Hysteresis: without
	// it, two lights at similar distance swap slots frame to frame and rebake both cubes each time.
	static constexpr float	PointSlotEvictFactor = 0.8f;
	// How far a light may drift before its cube is stale. Small enough that a moving torch rebakes
	// every frame, large enough that float noise on a static light does not.
	static constexpr float	PointLightMoveEpsilon = 1.0f;

	//TEXTURES
	IDirect3DCubeTexture9*	ShadowCubeMapTexture[PointLightMax];

	//SURFACES
	IDirect3DSurface9*		ShadowCubeMapSurface[PointLightMax][6];
	IDirect3DSurface9*		ShadowCubeMapDepthSurface; // single shared depth-stencil: faces render sequentially

	//SHADERS
	ShaderRecord*			ShadowCubeMapVertex;
	ShaderRecord*			ShadowCubeMapPixel;
	IDirect3DVertexShader9* ShadowCubeMapVertexShader;
	IDirect3DPixelShader9*	ShadowCubeMapPixelShader;
	ShaderRecord*			ShadowCubeMapInstancedVertex;		// optional; NULL shader = no cube instancing
	IDirect3DVertexShader9* ShadowCubeMapInstancedVertexShader;

	// Cube-face instancing. Groups are built once per cube bake over CubeMapGeoList (repeated opaque
	// meshes, keyed by buffer); CubeGeoGroup maps each list entry to its group or -1. Each face then
	// fills Visible with the copies its frustum keeps.
	struct CubeInstanceGroup {
		NiGeometryBufferData*			GeoData;
		NiGeometry*						First;		// packs the shared buffer before the instanced draw
		IDirect3DVertexDeclaration9*	Decl;
		UInt32							Total;		// copies in the whole cube list
		std::vector<int>				Visible;	// CubeMapGeoList indices drawn in this face
	};
	std::vector<CubeInstanceGroup> CubeGroupPool;
	std::unordered_map<NiGeometryBufferData*, int> CubeGroupIndex;
	int						CubeGroupCount;
	std::vector<int>		CubeGeoGroup;
	bool					CubeGeoInstanceable(NiGeometry* Geo);
	void					BuildCubeInstanceGroups();
	/// Draws one cube face: everything ungrouped (and groups with one visible copy) through Render(),
	/// then each group with two or more visible copies in one instanced call.
	void					DrawCubeFace(D3DXPLANE* Frustum, D3DXVECTOR4* BakeData, bool Instancing);
	/// Drops CubeMapGeoList entries whose shadow, cast outward from the camera-relative light out to
	/// FarPlane, cannot reach the view. Returns whether anything was dropped.
	bool					CullCubeCastersToView(const D3DXVECTOR3& LightPos, float FarPlane);

	//MISC
	D3DVIEWPORT9			ShadowCubeMapViewPort;
	bool					EnableStaticMaps;
	int						EnableStaticMapsFrameCount;
	int						EnableStaticMapsFrameThreshold = 30;

	//-------END SHADOW CUBE--------

	ShaderRecord*			CurrentVertex;
	ShaderRecord*			CurrentPixel;
	TESObjectCELL*			CurrentCell;
	bool					AlphaEnabled;
	D3DXVECTOR3				LookAtPosition;
	float					GameTime;

	// Reusable per-light node lists for cube map passes, cleared each frame
	// instead of allocating fresh std::map<int, std::vector> containers every frame.
	std::vector<NiNode*>	CubeMapRefMap[PointLightMax];
	std::vector<NiNode*>	CubeMapActorMap[PointLightMax];
	// Root nodes of the actors whose base passes write their smooth normal: every actor in this frame's
	// sun skin map (MapSkin), for the sun apply's actor mark, plus the point-shadow slots' actor casters
	// and the player, for the point apply. One set so the per-draw gate does one lookup per hop. Cleared
	// at the start of RenderShadowMaps; compared as pointers only, never dereferenced.
	std::unordered_set<NiAVObject*> ActorNormalRoots;
	// Scene point lights gathered each frame for the cube-map passes; pooled (cleared + refilled
	// by CollectSceneLights) instead of allocating a fresh vector per frame.
	std::vector<std::pair<int, NiPointLight*>> SceneLights;
	// Flattened renderable geometry for the current light, reused across all 6 cube faces.
	std::vector<NiGeometry*> CubeMapGeoList;
	// Camera-relative world matrices for CubeMapGeoList, computed once per light and reused
	// across all 6 faces instead of rebuilding each geo's matrix per visible face.
	std::vector<D3DMATRIX>	CubeMapGeoWorld;
	// Exterior shadow-casting geometry for the single live ortho pass, flattened once per frame.
	// BuildExteriorGeoItems applies the Forms filter, the ref-root + per-leaf frustum cull, and the
	// MinRadius cut during collection, so this pool is already filtered to exactly what gets drawn;
	// RenderShadowMap then iterates it and draws with no further culling. World transforms, bounds,
	// and instancing eligibility are precomputed here.
	struct ShadowGeoItem {
		NiGeometry*            Geo;
		NiGeometryBufferData*  GeoData;          // geomData->BuffData (NULL => skinned, drawn via RenderSkinnedGeo)
		D3DMATRIX              World;            // camera-relative; valid only when GeoData != NULL
		D3DXVECTOR3            Center;           // camera-relative world-bound center
		float                  Radius;           // world-bound radius
		bool                   BaseInstanceable; // instanceable ignoring the per-pass AlphaEnabled
		bool                   HasAlphaMask;     // alpha blend/test present (blocks instancing when AlphaEnabled)
		bool                   IsActor;          // ref is an actor/creature => dynamic caster (Stage 2 split)
		bool                   IsTree;           // ref is a Tree form => dynamic caster while DynamicTrees is on
	};
	// Pooled across frames; only the *Count fields reset each frame so capacity is retained.
	std::vector<ShadowGeoItem>  ShadowGeoPool;
	int                         ShadowGeoCount;
	// When true, BuildExteriorGeoItems/CollectExteriorGeo collect ANCHOR-relative centers/matrices
	// (subtract CollectAnchor) for a cached static bake against an anchor-relative ShadowViewProj; set/cleared
	// around each bake and tree composite (DrawStaticRegion, CompositeDynamicTrees). False (default) keeps the normal
	// camera-relative per-frame collection. Anchor-relative (not absolute-world) keeps coordinates small so
	// float32 shadow-map precision is preserved (absolute world coords ~1e5 make shadow edges flicker).
	bool                        CollectWorldSpace;
	D3DXVECTOR3                 CollectAnchor; // world origin the current cached bake draws relative to
	// When true (the per-frame actor overlay), CollectExteriorGeo skips rigid non-actor geometry during
	// collection so the walk doesn't build+store matrices for statics that the overlay would only discard.
	bool                        CollectSkinnedOnly;
	// The overlay's camera-side caster cull, camera-relative: a caster is dropped when the capsule its
	// shadow sweeps (its bound, moved along OverlaySweep) lies wholly outside one of the view planes and
	// misses the player's keep sphere. No top plane: water reflections show what lies above the view.
	bool                        OverlayViewCull;
	D3DXPLANE                   OverlayViewPlanes[4];
	D3DXVECTOR3                 OverlaySweep;
	D3DXVECTOR3                 OverlayKeepCenter;
	float                       OverlayKeepRadius;
	// When true (CompositeDynamicTrees), collection takes Tree-form refs only and never instances them,
	// since ShadowMapInstanced.vso cannot apply the branch wind transform.
	bool                        CollectTreesOnly;
	// True only while CompositeDynamicTrees is drawing. Gates the branch-wind path in Render(): the
	// cube-map passes share Render() but use ShadowCubeMap.vso, which has no such path and reads c63 as
	// its light position.
	bool                        TreeWindPass;
};

void CreateShadowsHook();
void CreateEditorShadowsHook();