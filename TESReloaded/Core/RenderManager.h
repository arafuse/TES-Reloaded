#pragma once
#include "BarkPassTable.h"
#include "NearShellMath.h"

#if defined(OBLIVION)
static NiNode** RenderWindowNode = (NiNode**)0x00B42CF4;
#elif defined(NEWVEGAS)
static NiNode** RenderWindowNode = (NiNode**)0x011FA008;
#endif

class NiD3DVertexShaderEx : public NiD3DVertexShader {
public:
	ShaderRecord*			ShaderProg;
	IDirect3DVertexShader9*	ShaderHandleBackup;
	char*					ShaderName;
	bool					isSkin;
	bool					isEyePosition;
	bool					isSun;
	bool					isTree;
	bool					isGrass;
	/// Our override outputs a sun half vector the stock shader never did (SLS2005, SLS2010), so OR's
	/// legacy base-pass highlight, which used to read nothing there, is held off to keep dry actors unchanged.
	bool					hasNewHalfVector;
	/// The bark pass this vertex shader draws, or BarkPass_None (BarkParallax).
	BarkPass				Bark;
};

class NiD3DPixelShaderEx : public NiD3DPixelShader {
public:
	ShaderRecord*			ShaderProg;
	IDirect3DPixelShader9*	ShaderHandleBackup;
	char*					ShaderName;
	bool					isSkin;
	bool					isRefraction;
	// A numbered NEAR-water surface shader: WATER000-011. The engine's pre-sky LOD water group always
	// binds WATER012+, the post-grass near group always WATER000-011, so the shader NUMBER is what
	// separates them - the NiAlphaProperty flags are not usable, they flip when the camera gets close.
	// The two per-draw blocks that trigger on the first near water (the mid-scene shadow apply and the
	// shell's water prep) each rebuilt this from the name, atoi included; the name never changes, so
	// it is classified once at shader creation instead.
	//
	// NOT for the shell's depth-buffer swap further down that same function: that one tests the WATER
	// prefix alone, deliberately widening to WATERHMAP* as well. Narrowing it to this flag would
	// change behaviour - see the comment there.
	bool					isNearWater;
	/// A numbered water-surface shader at any number (WATER followed by a digit): near WATER000-011 and
	/// LOD WATER012+, but not the WATERHMAP* and WATERDISPLACE* pre-passes. Gates WaterReflectionPlane.
	bool					isWaterSurface;
	/// A depth-writing first-pass pixel shader (PAR, near-land base layer) whose override outputs the
	/// POM shadow side channel on COLOR1. By name only: the override is loaded when ShaderProg is set.
	bool					isPOMShadowWriter;
	/// An alpha-blended pixel shader (near-land layers) whose override's COLOR1 side channel is blended
	/// into TESR_POMDepthBuffer by the draw's own blend state. By name only, like isPOMShadowWriter.
	bool					isPOMShadowBlender;
	/// A base-pass actor pixel shader that applies the wet-actors look from TESR_GEOM_Wetness.
	bool					isWetActor;
	/// A depth-writing actor base-pass pixel shader whose override outputs the actor's smooth normal on
	/// COLOR1 (ActorNormal.hlsl). By name only, like isPOMShadowWriter.
	bool					isActorNormalWriter;
	/// The distant (LOD) water pixel shader, whose override marks its pixels on COLOR1 so that ShadowsExteriors
	/// leaves them out of the far-terrain shadow. By name only, like isPOMShadowWriter.
	bool					isDistantWaterWriter;
	/// The bark pass this pixel shader draws when the vertex shader's matches, or BarkPass_None.
	BarkPass				Bark;
};

class RenderManager: public NiDX9Renderer {
public:
	void				Initialize();
	void				ResolveDepthBuffer();
	void				ResolvePreWaterDepthBuffer();
	void				ResolveDepthInto(IDirect3DTexture9* Target);
	void				GetSceneCameraData();
	void				SetupSceneCamera();
	/// SetupSceneCamera for an image-space pass that reads the near shell's own depth resolve
	/// mid-shell. projMatrix and its inverses keep the (M, F) row the shadow maps were baked against;
	/// only DepthProjMatrix switches to the shell's encoding (ShellDepth.Decode).
	void				SetupShellDepthCamera();
	void				SetSceneGraph();
	void				GetScreenSpaceBoundSize(NiPoint2* BoundSize, NiBound* Bound, NiCamera* Camera, float ZeroTolerance = 1e-5f);

	// --- Near shell via depth clear ------------------------------------------------------------
	// Pass 1 renders frustum [M, F] with the depth range untouched; depth is resolved; the depth
	// buffer is cleared; pass 2 renders frustum [n, M], also untouched, compositing over pass 1.
	// That is correct because anything inside M is geometrically in front of everything beyond it.
	//
	// ALL state here is static ON PURPOSE. TheRenderManager is the engine's own NiDX9Renderer
	// reinterpret-cast to RenderManager (Framework/Game.cpp:37), and sizeof(NiDX9Renderer) is 0xB00
	// (GameNi.h:3198), so every non-static member this class declares lands past the end of the
	// engine's allocation. Statics leave the object layout untouched.
	enum ScenePass {
		PassFull = 0,	// not inside a shell pass - the real (n, F) frustum
		PassFar  = 1,	// [M, F]
		PassNear = 2,	// [n, M], drawn on a cleared depth buffer
	};

	static void			UpdateNearShell();
	static void			ApplyPass(ScenePass Pass);
	/// DepthTested: whether this draw tests depth. Only such draws are stopped at M by the shell's clear.
	static void			StampPassProjection(D3DMATRIX* Proj, bool DepthTested);

	/// The shell's depth encoding this frame. ClearDepth is the shell's depth just past M: it stops the
	/// shell there in place of a far plane, and keeps out sky, cloud and sun shaders, which pin z == w
	/// and so land at 1.0. A pixel the shell never touched reads back at exactly this value.
	static NearShellMath::ShellDepth	ShellDepth;

	static ScenePass	CurrentPass;
	static bool			ShellActive;
	static float		ShellBoundary;	// M
	static float		RealNear;		// n, latched at frame start
	static float		RealFar;		// F, latched at frame start
	// Shell-pass draws that could have written depth: every draw submitted at PassNear EXCEPT the
	// SKY* ones, which the sub-1.0 clear rejects or the shell's far plane clips (see the increment in
	// RenderHook::TrackSetupShaderPrograms). Gates the depth flatten, and reported by NearShellDebug.
	// An upper bound on coverage, not a measure of it - a counted draw may still be depth-rejected.
	static int			ShellDraws;

	// Published to shaders as TESR_DepthProjectionTransform. A copy of projMatrix whose depth row
	// carries the encoding of whatever is currently in TESR_DepthBuffer - (M, F) while the shell is
	// active, since that buffer always holds the far pass's resolve - so a shader can linearize the
	// depth buffer no matter which pass it is rasterising in. projMatrix cannot serve both jobs: the
	// shell MUST rasterise with (n, M) or nothing inside M draws at all. Identical to projMatrix when
	// the shell is off, so the constant is correct and inert there. Written by SetupSceneCamera.
	static D3DMATRIX	DepthProjMatrix;

	D3DXMATRIX			InvViewProjMatrix;
	D3DXMATRIX			WorldViewProjMatrix;
	D3DXVECTOR4			CameraForward;
	D3DXVECTOR4			CameraPosition;
	IDirect3DSurface9*	BackBuffer;
	IDirect3DSurface9*	DepthSurface;
	IDirect3DTexture9*	DepthTexture;
	IDirect3DTexture9*	DepthTexturePreWater;
	IDirect3DTexture9*	DepthTextureINTZ;
	RECT				SaveGameScreenShotRECT;
	bool				IsSaveGameScreenShot;
	bool				FirstPersonView;
	bool				RESZ;
};