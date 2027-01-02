#pragma once

#include "VolumetricLightWeatherMath.h"

#if defined(NEWVEGAS)
#define ScreenshotFilenamePrefix "NewVegas"
#define SettingsPath "\\Data\\Shaders\\NewVegasReloaded\\"
#define MainSettingsFile "\\Data\\NVSE\\Plugins\\NewVegasReloaded.ini"
#define WeatherSettingsFile "\\Data\\NVSE\\Plugins\\NewVegasReloaded.Weather.ini"
#define ShadersPath "Data\\Shaders\\NewVegasReloaded\\"
#define EffectsPath "Data\\Shaders\\NewVegasReloaded\\"
#define DocFile "Data\\Docs\\NewVegasReloaded\\NewVegasReloaded.html"
#define WaterDisplacementMapSize 256.0f
#define WaterHeightMapSize 256.0f
#define kSettingNearDistance 0x01203148
#define kSettingWorldFoV 0x01203160
#define kSetting1stPersonFoV 0x0120316C
#define kSettingGridsToLoad 0x011C63D0
static const char* IntroMovie = "NVRGameStudios.bik";
static const char* MainMenuMovie = "\\Data\\Video\\NVRMainMenu.bik";
static const char* MainMenuMusic = "NVRMainMenu";
#elif defined(OBLIVION)
#define ScreenshotFilenamePrefix "Oblivion"
#define SettingsPath "\\Data\\Shaders\\OblivionReloaded\\"
#define MainSettingsFile "\\Data\\OBSE\\Plugins\\OblivionReloaded.ini"
#define WeatherSettingsFile "\\Data\\OBSE\\Plugins\\OblivionReloaded.Weather.ini"
#define ShadersPath "Data\\Shaders\\OblivionReloaded\\"
#define EffectsPath "Data\\Shaders\\OblivionReloaded\\"
#define DocFile "Data\\Docs\\OblivionReloaded\\OblivionReloaded.html"
#define WaterDisplacementMapSize 256.0f
#define WaterHeightMapSize 256.0f
#define kSettingNearDistance 0x00B03134
#define kSettingWorldFoV 0x00B0313C
#define kSetting1stPersonFoV 0x00000000
#define kSettingGridsToLoad 0x00B06A2C
static const char* IntroMovie = "ORGameStudios.bik";
static const char* MainMenuMovie = "ORMainMenu.bik";
static const char* MainMenuMusic = "Special\\ORMainMenu.mp3";
#elif defined(SKYRIM)
#define ScreenshotFilenamePrefix "Skyrim"
#define SettingsPath "\\Data\\Shadersfx\\SkyrimReloaded\\"
#define MainSettingsFile "\\Data\\SKSE\\Plugins\\SkyrimReloaded.ini"
#define WeatherSettingsFile "\\Data\\SKSE\\Plugins\\SkyrimReloaded.Weather.ini"
#define ShadersPath "Data\\Shadersfx\\SkyrimReloaded\\"
#define EffectsPath "Data\\Shadersfx\\SkyrimReloaded\\"
#define DocFile "Data\\Docs\\SkyrimReloaded\\SkyrimReloaded.html"
#define WaterDisplacementMapSize 256.0f
#define WaterHeightMapSize 256.0f
#define kSettingNearDistance 0x012C8D54
#define kSettingWorldFoV 0x012C8D78
#define kSetting1stPersonFoV 0x012C8D84
#define kSettingGridsToLoad 0x01241000
#define ColorData ColorType
static const char* IntroMovie = "";
static const char* MainMenuMovie = "";
static const char* MainMenuMusic = "";
#endif
#define WeatherColorsSize ((UInt32)TESWeather::kNumColorTypes * TESWeather::kNumTimeOfDay * 4)
#define SettingStringBuffer 80

static const UInt32*	SettingGridsToLoad				= (UInt32*)kSettingGridsToLoad;
static const UInt32*	SettingGridDistantCount			= (UInt32*)0x00B06A90; // Only Oblivion
static float*			SettingWorldFoV					= (float*)kSettingWorldFoV;
static float*			Setting1stPersonFoV				= (float*)kSetting1stPersonFoV;
static float*			SettingNearDistance				= (float*)kSettingNearDistance;
static float*			SettingLODFadeOutMultActors		= (float*)0x00B0762C; // Only Oblivion
static float*			SettingLODFadeOutMultItems		= (float*)0x00B07624; // Only Oblivion
static float*			SettingLODFadeOutMultObjects	= (float*)0x00B0761C; // Only Oblivion
static UInt32*			SettingMinGrassSize				= (UInt32*)0x00B09B20; // Only Oblivion
static float*			SettingGrassEndDistance			= (float*)0x00B09B18; // Only Oblivion
static float*			SettingGrassStartFadeDistance	= (float*)0x00B09B10; // Only Oblivion
static float*			SettingGrassWindMagnitudeMax	= (float*)0x00B09B30; // Only Oblivion
static float*			SettingGrassWindMagnitudeMin	= (float*)0x00B09B28; // Only Oblivion
static float*			SettingTexturePctThreshold		= (float*)0x00B08B6C; // Only Oblivion
static UInt32*			SettingMultiSample				= (UInt32*)0x00B06D0C; // Only Oblivion
static UInt8*			SettingHDR						= (UInt8*)0x00B06DE4; // Only Oblivion

struct SettingsMainStruct {

	struct MainStruct {
		char	MainFile[MAX_PATH];
		char	WeatherFile[MAX_PATH];
		char	ScreenshotPath[MAX_PATH];
		// Runs the effect chain on the floating-point scene, before the engine's tone mapping, instead
		// of on the SDR image after it. Independent of HDR10 output, which encodes the SDR frame at present.
		bool	RenderEffectsBeforeTonemap;
		bool	RemoveUnderwater;
		bool	RemovePrecipitations;
		bool	MemoryManagement;
		// Lets character controllers collide with ragdoll bones (the engine disables the pair).
		// Minimum real-time weather transition in seconds; 0 leaves transitions to the engine.
		float	WeatherMinTransitionTime;
		bool	FPSOverlay;
		bool	SaveSettings;
		bool	ReplaceIntro;
		bool	DirectionalLightOverride;
		float	MoonPhaseLumNew;
		float	MoonPhaseLumQtr;
		float	MoonPhaseLumHalf;
		float	MoonPhaseLumTQtr;
		float	MoonPhaseLumFull;
		float	InteriorDimmerCoeffDefault;		///< ambient light scale in interiors whose music type is Default; 1 leaves the cell alone
		float	InteriorDimmerCoeffPublic;		///< same, for music type Public
		float	InteriorDimmerCoeffDungeon;		///< same, for music type Dungeon
		UInt8	ScreenshotType;
		UInt8	AnisotropicFilter;
		UInt16	ScreenshotKey;
		int		WaterReflectionMapSize;
		// Smallest an object's world bound may appear and still be drawn into the water
		// reflection map, as a share of screen area: the product of its two NDC half-extents
		// times 100, so roughly 100 for a bound filling the view and falling as 1/distance^2.
		// Useful values are well under 1. 0 disables the cull entirely.
		float	WaterReflectionCullMinSize;
		bool	WaterReflectionPlanePick;		///< mirror the water reflection about the most visible water height instead of the engine's cell pick (WaterReflectionPlane.cpp)
		float	WaterReflectionFadeTime;		///< seconds for each half of the reflection fade (out, then in) when the reflection plane changes
		bool	OcclusionCulling;				///< skip references hidden in the last far pass (OcclusionCulling.cpp)
		float	OcclusionAlwaysDrawDistance;	///< references whose bound is nearer than this are never culled
		float	OcclusionCameraCutDistance;		///< camera move per frame above which last frame's results are dropped
		UInt32	OcclusionMaxQueries;			///< occlusion queries issued per frame at most; the rest are drawn
		UInt8	OcclusionCullActors;			///< 0 actors are never queried, 1 queried and counted but never culled, 2 culled like statics
		float	OcclusionActorMargin;			///< world units added to an actor's query bound for its movement while results are a frame late
		float	FarPlaneDistance;
		float	FoV;
		UInt8	NearShellEnabled;				///< 0 never, 1 always, 2 only while the near distance is below RenderManager's NearShellAutoDistance
		float	NearShellBoundary;
		float	VolumetricLightResolution;
		float	VolumetricLightFadeTime;		///< seconds the haze and light shafts take to follow a sudden change of weather or light (0 = at once)
		float	VolumetricLightRainGlow;		///< how much stronger haze and light shafts are after rain (0 = off, 1 = default, up to 2)
		float	VolumetricLightDawnMist;		///< how thick the mist in valleys around sunrise is (0 = off, 1 = default, up to 2)
		// Runs the post chain as a 3-buffer rotation instead of copying through the render target
		// between effects. Removes nearly every full-screen FP16 StretchRect in the chain.
		// Default ON - the legacy path is left byte-identical so this can still be A/B'd in game.
		UInt8	EffectChainPingPong;
	};
	
	struct CameraModeStruct {
		bool		Enabled;
		bool		ChasingFirst;
		bool		ChasingThird;
		UInt8		Crosshair;
		float		NearDistanceFirst;
		float		NearDistanceThird;
		NiPoint3	Offset;
		NiPoint3	DialogOffset;
	};

	struct EquipmentModeStruct {
		bool		Enabled;
		bool		SleepingEquipment;
		bool		SwimmingEquipment;
		UInt16		TorchKey;
		UInt16		CombatEquipmentKey;
		float		DualBlockDelay;
		NiPoint3	ShieldOnBackPos;
		NiPoint3	ShieldOnBackRot;
		NiPoint3	WeaponOnBackPos;
		NiPoint3	WeaponOnBackRot;
		NiPoint3	TwoHandWeaponOnBackPos;
		NiPoint3	TwoHandWeaponOnBackRot;
		NiPoint3	BowOnBackPos;
		NiPoint3	BowOnBackRot;
		NiPoint3	StaffOnBackPos;
		NiPoint3	StaffOnBackRot;
		NiPoint3	TorchOnBeltPos;
		NiPoint3	TorchOnBeltRot;
	};
	
	struct GrassModeStruct {
		bool	Enabled;
	};

	struct MountedCombatStruct {
		bool		Enabled;
		NiPoint3	WeaponOnBackPos;
		NiPoint3	WeaponOnBackRot;
		NiPoint3	TwoHandWeaponOnBackPos;
		NiPoint3	TwoHandWeaponOnBackRot;
		NiPoint3	BowOnBackPos;
		NiPoint3	BowOnBackRot;
		NiPoint3	StaffOnBackPos;
		NiPoint3	StaffOnBackRot;
	};
	
	struct SleepingModeStruct {
		bool	Enabled;
		UInt8	Mode;
	};
	
	struct WeatherModeStruct {
		bool		Enabled;
		NiPoint3	CoeffNight;
		NiPoint3	CoeffFog;
		NiPoint3	CoeffSun;
	};
	
	struct ShadowModeStruct {
		bool	MultiPointLighting;
		float	NearQuality;
	};

	struct ShadersStruct {
		bool Blood;
		bool Grass;
		bool NightEye;
		bool POM;
		bool Skin;
		bool Terrain;
		bool Water;
	};

	struct EffectsStruct {
		bool AmbientOcclusion;
		bool Bloom;
		bool Cinema;
		bool Coloring;
		bool DepthOfField;
		bool GodRays;
		bool KhajiitRays;
		bool MotionBlur;
		bool Precipitations;
		bool Sharpening;
		bool SMAA;
		bool TAA;
		bool SnowAccumulation;
		bool Underwater;
		bool WaterLens;
		bool WetWorld;
		bool VolumetricFog;
		bool VolumetricLight;
		bool Extra;
	};

	struct MenuStruct {
		char	TextFont[40];
		char	TextFontStatus[40];
		char	ValueFormat[5];
		bool	InfoEnabled;
		UInt8	TextColorNormal[3];
		UInt8	TextShadowColorNormal[3];
		UInt8	TextColorSelected[3];
		UInt8	TextShadowColorSelected[3];
		UInt8	TextColorEditing[3];
		UInt8	TextShadowColorEditing[3];
		UInt8	TextSize;
		UInt8	TextSizeStatus;
		UInt8	KeyEnable;
		UInt8	KeyUp;
		UInt8	KeyDown;
		UInt8	KeyLeft;
		UInt8	KeyRight;
		UInt8	KeyPageUp;
		UInt8	KeyPageDown;
		UInt8	KeyAdd;
		UInt8	KeySubtract;
		UInt8	KeySave;
		UInt8	KeyEditing;
		int		PositionX;
		int		PositionY;
		int		InfoPositionX;
		int		InfoPositionY;
		int		TitleColumnSize;
		int		MainItemColumnSize;
		int		ItemColumnSize;
		int		InfoColumnSize;
		int		RowSpace;
		int		RowsPerPage;
		float	StepValue;
	};

	struct PurgerStruct {
		bool	Enabled;
		bool	PurgeTextures;
		bool	PurgeCells;
		UInt16	Key;
		int		Time;
	};

	struct GravityStruct {
		bool	Enabled;
		float	Value;
	};

	struct DodgeStruct {
		bool	Enabled;
		bool	DoubleTap;
		UInt8	AcrobaticsLevel;
		float	DoubleTapTime;
	};
	
	/// Merges clusters of matching NPC-carried lights into one light (LightMerge.h).
	struct LightMergeStruct {
		bool	Enabled;
		float	JoinDistance;		// a matching light this close to a cluster's centroid joins it
		float	LeaveDistance;		// a member leaves only beyond this (> JoinDistance)
		float	FadeTime;			// seconds a light takes to fade into or out of a cluster
		float	BrightnessExponent;	// leader brightness = (sum of (radius / group radius)^2)^exponent; 0.5 = sqrt(N) for equal lights
		float	ColorTolerance;		// max per-channel diffuse difference for two lights to match
		float	RadiusRatio;		// max ratio of largest to smallest radius in a cluster
	};
	
	struct FlyCamStruct {
		bool	Enabled;
		UInt8	KeyAdd;
		UInt8	KeySubtract;
		float	ScrollMultiplier;
		float	StepValue;
	};

	struct DevelopStruct {
		bool	CompileShaders;
		bool	CompileEffects;
		UInt8	TraceShaders;
		UInt8	LogShaders;
		UInt8	ProfileShadows;
		UInt8	ProfileEffects;
		UInt8	ProfileFrame;
		UInt8	ProfileDrawCensus;	// adds the DrawStats census to the ProfileFrame report
		UInt8	ProfileSampler;		// key code: toggles the main-thread sampling profiler
		int		ProfileSamplerHz;
		UInt8	NearShellDebug;			///< 1 logs the shell each frame, 2 also skips it, 3 also paints the seam debug view, 4 depth contours
		UInt8	OcclusionCullDebug;		///< 1 logs occlusion stats each second, 2 freezes the first hidden set after a load, 3 measures without culling
		UInt8	LogSunShadowStealth;	// logs the player sun shadow probe about once a second
		UInt8	LogWetActors;			// logs player and nearest-NPC wetness about once a second
		UInt8	LightMergeDebug;		///< 1 logs per-frame light cost for 300 frames after each load or cell change
		UInt8	ValleyMistDebug;		///< 1 logs the valley mist map and strength, 2 also forces full mist
	};

	/// Native HDR10 output through DXVK's swapchain extension (Hdr10Output.cpp); DXVK only.
	struct HDR10Struct {
		bool	Enabled;			///< read once at startup: switches the swapchain to HDR10 at device creation
		float	PaperWhite;			///< nits that SDR white maps to before highlight expansion
		float	PeakBrightness;		///< nits that expanded highlights reach; 0 = the peak the display reports
		float	Gamma;				///< power that decodes the SDR frame to linear
		float	HighlightStart;		///< linear SDR level above which highlights expand toward the peak
		float	GamutExpansion;		///< 0 = exact BT.709 colour, 1 = BT.709 values read as P3 primaries
	};

	MainStruct					Main;
	CameraModeStruct			CameraMode;
	EquipmentModeStruct			EquipmentMode;
	GrassModeStruct				GrassMode;
	MountedCombatStruct			MountedCombat;
	SleepingModeStruct			SleepingMode;
	WeatherModeStruct			WeatherMode;
	ShadowModeStruct			ShadowMode;
	ShadersStruct				Shaders;
	EffectsStruct				Effects;
	MenuStruct					Menu;
	PurgerStruct				Purger;
	GravityStruct				Gravity;
	DodgeStruct					Dodge;
	LightMergeStruct			LightMerge;
	FlyCamStruct				FlyCam;
	HDR10Struct					HDR10;
	DevelopStruct				Develop;
};

/// Most point lights that can cast shadows at once: one cube map, one sampler in ShadowsPoint.fx and one
/// component of the per-slot luminance constants each. ShadowsPoint.fx has no sampler register left for more.
static const int PointShadowLightMax = 12;

struct SettingsShadowStruct {
	typedef std::vector<UInt32> ExcludedFormsList;

	struct FormsStruct {
		bool				Activators;
		bool				Actors;
		bool				Apparatus;
		bool				Books;
		bool				Containers;
		bool				Doors;
		bool				Furniture;
		bool				Misc;
		bool				Statics;
		bool				Trees;
	};

	struct ExteriorsStruct {
		FormsStruct			Forms[4];
		bool				Enabled[4];
		bool				AlphaEnabled[4];
		int					ShadowMapSize[4];
		float				Darkness;
		float				ShadowMapRadius[4];
		float				ShadowMapFarPlane;
		float				OrthoOcclusionBias;		// [ExteriorsOrtho] OcclusionBias, in world units
		float				SunUpThreshold;
		float				RebakeMarginNear;
		float				RebakeMarginFar;
		float				RebakeSunInterval;
		bool				CacheStaticShadows;
		bool				RebakeMovedStatics;		// [Exteriors] RebakeMovedStatics: redraw a cached map when a static in it moves
		bool				DynamicTrees;			// [Exteriors] DynamicTrees: redraw trees every frame so they sway
		bool				DynamicTreesFar;		// [Exteriors] DynamicTreesFar: DynamicTrees for the far map too
		int					DynamicTreesFarInterval;	// [Exteriors] DynamicTreesFarInterval: redraw the far map's trees every Nth frame (1..8)
		bool				InstanceDynamicTrees;	// [Exteriors] InstanceDynamicTrees: batch repeated tree meshes in the dynamic-tree composites
		float				FadeTime;				// [Exteriors] FadeTime: static-map crossfade seconds (0 = off)
		float				DarknessFadeTime;		// [Exteriors] DarknessFadeTime: seconds to follow a change of darkness with the weather (0 = at once)
		bool                UsePostProcessing;
		bool				SunShadowStealth;		// [Exteriors] SunShadowStealth: sun shadow lowers the player's light level
		bool				IsPlayerInSunShadow;	// [Exteriors] IsPlayerInSunShadow: run the player sun shadow probe for the OBSE command
		bool				UseIntervalUpdate;
		bool				UseInstancing;
		bool				StitchStrips;			// [Exteriors] StitchStrips: draw each multi-strip mesh in one call in every shadow pass
		bool				SkinViewCull;			// [ExteriorsSkin] ViewCull: skip actors whose shadow cannot reach the view or the player
		float				SkinMinRadius;			// [ExteriorsSkin] MinRadius: actor-overlay pieces with a smaller bound radius are not drawn
		float				deferredNormBias;
		float				deferredFarNormBias;
		float				deferredConstBias;
		float				deferredFarConstBias;
		float				deferredSkinConstBias;	// actor (skin map) depth bias; falls back to deferredConstBias
		float				deferredSkinGroundBias;	// flat skin map depth bias for receivers that are not marked actors
		float				deferredSkinTerminatorWidth;	// N.L band over which marked actors darken along their smooth normal; 0 = off
		bool				AdaptiveBias;			// 0 = legacy bias math (see Shadows.ini)
		float				BiasTerminatorWidth;	// smoothstep upper bound on N.L
		float				BiasMaxSlope;			// clamp on the slope-scaled bias multiplier
		ExcludedFormsList	ExcludedForms;
	};

	/// [FarTerrain]: the shadow map of the distant landscape, read by the VolumetricLight and
	/// ShadowsExteriors effects.
	struct FarTerrainStruct {
		float				Strength;			// share of the haze's light that distant mountains block, 0..1 (0 = off)
		float				GroundStrength;		// strength of the shadows distant land casts on itself, 0..1 (0 = off)
		int					ShadowMapSize;		// pixels; 0 = never created. Read at startup only
		float				ShadowMapRadius;	// game units covered on each side of the player
		float				FadeTime;			// seconds to blend over to an updated map (0 = at once)
	};

	// Unified point-light shadow settings: one section governing both interiors and exteriors
	// (the point system behaves identically in both apart from the light count — no weather tiers).
	struct PointStruct {
		FormsStruct			Forms;
		bool				Enabled;
		bool				UsePostProcessing;
		bool				AlphaEnabled;
		bool				TorchesCastShadows;
		int					ShadowCubeMapSize;
		int					LightCountInt;		// active cube-map lights in interiors, clamped 1..PointShadowLightMax
		int					LightCountExt;		// active cube-map lights in exteriors, clamped 1..PointShadowLightMax
		float				LightRadiusMin;		// candidate light radius bounds (NiPointLight::Spec.r)
		float				LightRadiusMax;
		float				MaxDistance;		// max light distance from player to cast shadows
		float				Bias;				// depth bias in normalized cube distance (scales with light radius)
		float				FadeTime;			// seconds a slot takes to fade its shadow in or out (0 = snap)
		float				Strength;			// fraction of a lamp's own light its shadow removes, 0..1 (above 1 would remove other lights' share)
		float				FogStrength;		// multiplies Strength under full volumetric fog (1 = unchanged, 0 = none)
		bool				UseInstancing;		// [Point] UseInstancing: draw a cube face's repeated opaque meshes in one call each
		bool				ViewCull;			// [Point] ViewCull: cubes rebaked every frame skip casters whose shadow cannot reach the view
		bool				ActorsEveryFrame;	// [Point] ActorsEveryFrame: rebake every cube with an actor in reach each frame
		ExcludedFormsList	ExcludedForms;
	};

	ExteriorsStruct		Exteriors;
	PointStruct			Point;

	// Weather-driven darkness tiers for exterior sun shadows: ExteriorsAlt = overcast, ExteriorsPrecip = rainy/snowy.
	// Full ExteriorsStruct copies (not just a Darkness float) so SelectExteriorShadowSettings can swap the
	// whole config in one call; only .Darkness differs from the base Exteriors struct.
	ExteriorsStruct		ExteriorsAlt;
	ExteriorsStruct		ExteriorsPrecip;
	FarTerrainStruct	FarTerrain;
};

struct SettingsWaterStruct {
	float choppiness;
	float waveWidth;
	float waveSpeed;
	float reflectivity;
	float causticsStrength;
	float causticsStrengthS;
	float shoreFactor;
	float shoreMovement;
	float turbidity;
	float inScattCoeff;
	float inExtCoeff_R;
	float inExtCoeff_G;
	float inExtCoeff_B;
	float depthDarkness;
	float LODdistance;
	float MinLOD;
	float LensTimeMultA;
	float LensTimeMultB;
	float LensTime;
	float LensAmount;
	float LensViscosity;
};

struct SettingsGrassStruct {
	bool WindEnabled;
	int GrassDensity;
	float WindCoefficient;
	float SwaySpeed;					///< Grass sway animation speed; 1 matches the vanilla sway at timescale 30, at any timescale
	float ScaleX;
	float ScaleY;
	float ScaleZ;
	float MinHeight;
	float MinDistance;
	float MaxDistance;
	bool CollisionEnabled;				///< Master switch for all actor collision: tall-grass bending, groundcover press and shrub bending
	float CollisionRadius;
	float CollisionStrength;
	float CollisionFlattenStrength;
	float CollisionRecoveryTime;
	float CollisionSpringiness;
	bool CollisionScaleByActorSize;		///< Scale CollisionRadius, GroundcoverPressRadius and TreeCollisionRadius by each actor's first-seen bound radius
	float CollisionReferenceRadius;		///< Actor bound radius at which the collision radii apply unscaled
	float GroundcoverMaxHeight;			///< Grass models at or below this model-space height are groundcover: pressed, never bent
	bool GroundcoverPress;				///< Press groundcover under nearby actors; off still keeps groundcover out of collision bending
	float GroundcoverPressRadius;		///< World units around an actor that press groundcover
	float GroundcoverPressStrength;		///< How far pressed groundcover squashes down and shrinks toward the foot; 0 disables the press, capped at 0.9
	float GroundcoverPressDarkening;	///< Fraction of the light removed at the centre of the press
	bool TreeCollision;					///< Bend small SpeedTree trees and shrubs away from nearby actors
	float TreeCollisionMaxBound;		///< BSTreeNode world bound radius at or below which a tree bends
	float TreeCollisionRadius;			///< World units around an actor that push foliage
	float TreeCollisionStrength;		///< Maximum sideways push, world units
	float TreeCollisionFlattenStrength;	///< Maximum downward push, world units
	bool TreeCover;						///< Scale the sneaking player's detection light level by small-tree cover
	float TreeCoverLightReduction;		///< Fraction of the light level removed at full cover
	bool TreeCoverBlockLOS;				///< Shrubs the sneaking player is inside block observers' line of sight
	float TreeCoverLOSDepth;			///< Effective foliage depth, world units, along a sight line that blocks it
	bool GrassCover;					///< Scale the sneaking player's detection light level by tall-grass cover
	float GrassCoverLightReduction;		///< Fraction of the light level removed at full grass cover
	float GrassCoverMinHeight;			///< Clump top above the player's feet, world units, where cover begins
	float GrassCoverFullHeight;			///< Clump top above the player's feet where a clump counts fully
	float GrassCoverRadius;				///< World units around the player scanned for grass clumps
	float GrassCoverOpacity;			///< How much one full-height clump blocks, 0-1; overlapping clumps compound
	bool GrassCoverBlockLOS;			///< Tall grass around the sneaking player blocks observers' line of sight
	float GrassCoverLOSDepth;			///< Effective grass depth, world units, along a sight line that blocks it
};

/// Parallax settings from POM\POM.ini.
struct SettingsPOMStruct {
	float HeightMapScale;	///< UV offset per unit of height; 0.04 is the stock parallax depth
	float ShadowReliefScale;	///< World units the shadow receiver rises at height 1 (TESR_POMDepthBuffer); 0 = flat
	float BarkParallaxScale;		///< Tree bark UV offset per unit of height (diffuse alpha); 0 disables it
	float BarkParallaxFadeDistance;	///< Eye distance at which bark parallax has faded to zero; <= 0 never fades
	float BarkShadowReliefScale;	///< World units the bark shadow receiver rises at height 1 (TESR_POMDepthBuffer); 0 = flat
};

struct SettingsTerrainStruct {
	float DistantSpecular;
	float DistantNoise;
	float NearSpecular;
	float MiddleSpecular;
	float ParallaxScale;			///< Near-land parallax UV offset per unit of height (diffuse alpha); 0 disables it.
	float ParallaxFadeDistance;		///< Eye distance at which near-land parallax has faded to zero; <= 0 never fades.
	float ShadowReliefScale;		///< World units the near-land shadow receiver rises at height 1 (TESR_POMDepthBuffer); 0 = flat
};

struct SettingsSkinStruct {
	float Attenuation;
	float SpecularPower;
	float MaterialThickness;
	float RimScalar;
	float CoeffRed;
	float CoeffGreen;
	float CoeffBlue;
	bool UseVanillaShaders;
};

struct SettingsGodRaysStruct {
	bool TimeEnabled;
	bool SunGlareEnabled;
	int LightShaftPasses;
	float RayIntensity;
	float RayLength;
	float RayDensity;
	float RayVisibility;
	float Luminance;
	float GlobalMultiplier;
	float RayR;
	float RayG;
	float RayB;
	float Saturate;
};

struct SettingsKhajiitRaysStruct {
	int mLightShaftPasses;
	float mRayIntensity;
	float mRayLength;
	float mRayDensity;
	float mRayVisibility;
	float mLuminance;
	float mGlobalMultiplier;
	float mRayR;
	float mRayG;
	float mRayB;
	float mSaturate;

	int sLightShaftPasses;
	float sRayIntensity;
	float sRayLength;
	float sRayDensity;
	float sRayVisibility;
	float sLuminance;
	float sGlobalMultiplier;
	float sRayR;
	float sRayG;
	float sRayB;
	float sSaturate;

	float phaseLumQtr;
	float phaseLumHalf;
	float phaseLumTQtr;
	float phaseLumFull;
};

struct SettingsDepthOfFieldStruct {
	bool Enabled;
	bool DistantBlur;
	UInt8 Mode;
	float DistantBlurStartRange;
	float DistantBlurEndRange;
	float BaseBlurRadius;
	float BlurFallOff;
	float Radius;
	float DiameterRange;
	float NearBlurCutOff;
};

struct SettingsAmbientOcclusionStruct {
	bool Enabled;
	float RadiusMultiplier;
	float StrengthMultiplier;
	float ClampStrength;
	float AngleBias;
	float Range;
	float LumThreshold;
	float BlurDropThreshold;
	float BlurRadiusMultiplier;
	bool TemporalEnabled;		///< Run AmbientOcclusionTemporal.fx (per-frame noise + accumulation) instead of AmbientOcclusion.fx
	float TemporalBlend;		///< Steady-state history weight of the temporal accumulation
	float TemporalDepthReject;	///< Relative depth mismatch above which the reprojected history is dropped
};

struct SettingsColoringStruct {
	float Strength;
	float BaseGamma;
	float Fade;
	float Contrast;
	float Saturation;
	float Bleach;
	float BleachLuma;
	float ColorCurve;
	float ColorCurveR;
	float ColorCurveG;
	float ColorCurveB;
	float EffectGamma;
	float EffectGammaR;
	float EffectGammaG;
	float EffectGammaB;
	float Linearization;
};

struct SettingsCinemaStruct {
	UInt8 Mode;
	float AspectRatio;
	float VignetteRadius;
	float VignetteDarkness;
	float ChromaticAberrationPower;
};

struct SettingsSpecularStruct {
	float SpecularPower;
	float FresnelPowerObjects;
	float FresnelPowerActors;
	float SunPower;
};

struct SettingsBloomStruct {
	float BloomIntensity;
	float OriginalIntensity;
	float BloomSaturation;
	float OriginalSaturation;
	float Luminance;
	float MiddleGray;
	float WhiteCutOff;
};

struct SettingsPrecipitationsStruct {
	struct RainStruct {
		float Slant;	///< Rain fall-line tilt (horizontal per vertical) at full wind speed; 0 keeps rain vertical
		bool IsRainHittingPlayer;	///< Runs the player rain probe for the OBSE command; off, the command returns 0
	};
	
	struct SnowStruct {
		float DepthStep;
		float Flakes;
		float Speed;
		float Slant;	///< Snowfall tilt (horizontal per vertical) at full wind speed; 0 keeps snow vertical
	};
	
	struct WetWorldStruct {
		float Amount;
		float Increase;
		float Decrease;
		float PuddleCoeff_R;
		float PuddleCoeff_G;
		float PuddleCoeff_B;
		float PuddleSpecularMultiplier;
	};

	struct SnowAccumulationStruct {
		float Amount;
		float Increase;
		float Decrease;
		float SunPower;
		float BlurNormDropThreshhold;
		float BlurRadiusMultiplier;
	};

	/// [WetActors]: actors soak up rain and dry off again (WetActors.cpp).
	struct WetActorsStruct {
		bool	Enabled;			///< Master switch for wetness tracking and the shader terms
		float	SoakTime;			///< Real seconds in full rain from dry to fully wet
		float	DryTime;			///< Real seconds out of the rain from fully wet to dry
		float	InteriorDryTime;	///< Real seconds in an interior cell (no worldspace) from fully wet to dry
		float	DryPerSkippedHour;	///< Wetness lost per game hour skipped by waiting, sleeping or fast travel
		int		NPCExposure;		///< 0 = Simple (raining and outdoors), 1 = Probe (rain probe within ProbeRadius)
		float	ProbeRadius;		///< Probe NPCs within this distance of the player; capped at the ortho map radius
		int		MaxProbedNPCs;		///< Most NPCs probed per frame, nearest first; capped at RainProbeMaxActors
		float	Darkening;			///< How much fully wet porous surfaces darken, 0..1
		float	Sheen;				///< Strength of the wet sky sheen and sun glint
		float	Glossiness;			///< Sun glint exponent
	};

	RainStruct				Rain;
	SnowStruct				Snow;
	WetWorldStruct			WetWorld;
	SnowAccumulationStruct	SnowAccumulation;
	WetActorsStruct			WetActors;
};

struct SettingsMotionBlurStruct {
	bool Enabled;
	float GaussianWeight;
	float BlurScale;
	float BlurOffsetMax;
	float BlurCutOff;
};

struct SettingsSharpeningStruct {
	float Strength;
	float Clamp;
	float Offset;
};

struct SettingsTAAStruct {
	float Sharpening;
	float ClampRadius;
	float BlendWeight;
	bool  JitterEnabled;
	int	  JitterPattern;
};

struct SettingsVolumetricFogStruct {
	float Exponent;
	float ColorCoeff;
	float Amount;
	float MaxDistance;
};

struct SettingsWeatherStruct {
	char					LowerLayer[80];
	char					UpperLayer[80];
	UInt8					WindSpeed;
	UInt8					CloudSpeedLower;
	UInt8					CloudSpeedUpper;
	UInt8					TransDelta;
	UInt8					SunGlare;
	UInt8					SunDamage;
	float					FogNearDay;
	float					FogNearNight;
	float					FogFarDay;
	float					FogFarNight;
	TESWeather::ColorData	Colors[TESWeather::kNumColorTypes];
	float					HDR[14];
};

typedef std::map<std::string, SettingsWaterStruct> SettingsWaterList;
typedef std::map<std::string, SettingsDepthOfFieldStruct> SettingsDepthOfFieldList;
typedef std::map<std::string, SettingsAmbientOcclusionStruct> SettingsAmbientOcclusionList;
typedef std::map<std::string, SettingsColoringStruct> SettingsColoringList;
typedef std::map<std::string, SettingsBloomStruct> SettingsBloomList;
typedef std::map<std::string, SettingsMotionBlurStruct> SettingsMotionBlurList;
typedef std::map<std::string, SettingsWeatherStruct> SettingsWeatherList;
typedef std::map<std::string, SettingsVolumetricLightStruct> SettingsVolumetricLightList;
typedef std::map<std::string, std::string> DefinitionsList;
typedef std::map<UInt32, std::string> SectionsList;
typedef std::map<std::string, float> SettingsList;

class SettingManager {
public:
	SettingManager();

	void							LoadSettings();
	void							SaveSettings(const char* Item, const char* Definition, const char* Section);
	DefinitionsList					GetMenuItems();
	DefinitionsList					GetMenuDefinitions(const char* Item);
	SectionsList					GetMenuSections(const char* Item, const char* Definition);
	SettingsList					GetMenuSettings(const char* Item, const char* Definition, const char* Section, UInt32 SelectedSectionKey);
	void							SetMenuSetting(const char* Item, const char* Definition, const char* Section, UInt32 SelectedSectionKey, const char* Setting, float Value);
	bool							GetMenuShaderEnabled(const char* Name);
	SettingsWaterStruct*			GetSettingsWater(const char* PlayerLocation);
	SettingsDepthOfFieldStruct*		GetSettingsDepthOfField(const char* Section);
	SettingsAmbientOcclusionStruct*	GetSettingsAmbientOcclusion(const char* Section);
	SettingsColoringStruct*			GetSettingsColoring(const char* PlayerLocation);
	SettingsBloomStruct*			GetSettingsBloom(const char* PlayerLocation);
	SettingsMotionBlurStruct*		GetSettingsMotionBlur(const char* Section);
	SettingsWeatherStruct*			GetSettingsWeather(const char* WeatherName);
	/// The section of VolumetricLight.ini named WeatherName, or NULL if it has none.
	SettingsVolumetricLightStruct*  GetSettingsVolumetricLight(const char* WeatherName);
	/// Settings Weather uses: its own section, else worked out from the closest basic weather and its own
	/// current colours, else [Default].
	SettingsVolumetricLightStruct	ResolveSettingsVolumetricLight(TESWeather* Weather);
	/// Name of the basic weather (an INI section such as "Clear") closest to Weather, judged by its own look.
	const char*				MatchBasicWeather(TESWeather* Weather);
	void							SetSettingsWeather(TESWeather* Weather);
	SettingsWeatherStruct*			CreateSettingsWeather(const char* WeatherName);

    const char*                     CreateProfileString = "Create New Profile";
	char							CurrentPath[MAX_PATH];
	bool							GameLoading;
	float							DefaultFov;
	SettingsMainStruct				SettingsMain;
	SettingsGrassStruct				SettingsGrass;
	SettingsPOMStruct				SettingsPOM;
	SettingsTerrainStruct			SettingsTerrain;
	SettingsSkinStruct				SettingsSkin;
	SettingsGodRaysStruct			SettingsGodRays;
	SettingsKhajiitRaysStruct		SettingsKhajiitRays;
	SettingsCinemaStruct			SettingsCinema;
	SettingsSpecularStruct			SettingsSpecular;
	SettingsPrecipitationsStruct	SettingsPrecipitations;
	SettingsTAAStruct				SettingsTAA;
	SettingsSharpeningStruct		SettingsSharpening;
	SettingsVolumetricFogStruct		SettingsVolumetricFog;
	SettingsShadowStruct			SettingsShadows;

private:
	char Water_choppiness[8];
	char Water_waveWidth[8];
	char Water_waveSpeed[8];
	char Water_reflectivity[8];
	char Water_causticsStrength[8];
	char Water_causticsStrengthS[8];
	char Water_shoreFactor[8];
	char Water_shoreMovement[8];
	char Water_turbidity[8];
	char Water_inScattCoeff[8];
	char Water_inExtCoeff_R[8];
	char Water_inExtCoeff_G[8];
	char Water_inExtCoeff_B[8];
	char Water_depthDarkness[8];
	char Water_LODdistance[8];
	char Water_MinLOD[8];
	char Water_LensTimeMultA[8];
	char Water_LensTimeMultB[8];
	char Water_LensTime[8];
	char Water_LensAmount[8];
	char Water_LensViscosity[8];

	char Coloring_Strength[8];
	char Coloring_BaseGamma[8];
	char Coloring_Fade[8];
	char Coloring_Contrast[8];
	char Coloring_Saturation[8];
	char Coloring_Bleach[8];
	char Coloring_BleachLuma[8];
	char Coloring_ColorCurve[8];
	char Coloring_ColorCurveR[8];
	char Coloring_ColorCurveG[8];
	char Coloring_ColorCurveB[8];
	char Coloring_EffectGamma[8];
	char Coloring_EffectGammaR[8];
	char Coloring_EffectGammaG[8];
	char Coloring_EffectGammaB[8];
	char Coloring_Linearization[8];

	char Bloom_BloomIntensity[8];
	char Bloom_OriginalIntensity[8];
	char Bloom_BloomSaturation[8];
	char Bloom_OriginalSaturation[8];
	char Bloom_Luminance[8];
	char Bloom_MiddleGray[8];
	char Bloom_WhiteCutOff[8];

	SettingsWaterList				SettingsWater;
	SettingsDepthOfFieldList		SettingsDepthOfField;
	SettingsAmbientOcclusionList	SettingsAmbientOcclusion;
	SettingsColoringList			SettingsColoring;
	SettingsBloomList				SettingsBloom;
	SettingsMotionBlurList			SettingsMotionBlur;
	SettingsWeatherList				SettingsWeather;
	SettingsVolumetricLightList		SettingsVolumetricLight;

};

void CreateSettingsHook();