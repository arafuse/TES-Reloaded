#include "FarTerrainShadow.h"
#include "FarTerrainShadowMath.h"

using namespace FarTerrainShadowMath;

static const void*	kVftNiNode		= (void*)0x00A7E38C;
static const void*	kVftNiTriShape	= (void*)0x00A7ED5C;

/// Units the landscape is lowered by when drawn. The LOD mesh can lie above the real ground, which would
/// otherwise shade the air just over it.
static const float	kSink			= 300.0f;

static IDirect3DTexture9*	MapTexture	= NULL;
static IDirect3DSurface9*	MapSurface	= NULL;
static IDirect3DSurface9*	MapDepth	= NULL;
static UInt32				MapSize		= 0;

static bool			Baked				= false;
static float		BakedCenter[3];
static float		BakedLight[3];
static float		BakedRadius			= 0.0f;
static UInt32		BakedFingerprint	= 0;

static std::vector<NiGeometry*>	Pieces;

static void CollectPieces(NiAVObject* Object) {
	if (!Object || (Object->m_flags & NiAVObject::kFlag_AppCulled)) return;
	const void* Vft = *(void**)Object;
	if (Vft == kVftNiNode) {
		NiNode* Node = (NiNode*)Object;
		for (int i = 0; i < Node->m_children.end; i++) CollectPieces(Node->m_children.data[i]);
	}
	else if (Vft == kVftNiTriShape && ((NiGeometry*)Object)->geomData) {
		Pieces.push_back((NiGeometry*)Object);
	}
}

static bool HasEngineBuffers(NiGeometry* Geo) {
	return Geo->geomData->BuffData && Geo->shader;
}

static bool HasSystemVertices(NiGeometry* Geo) {
	NiTriShapeData* Data = (NiTriShapeData*)Geo->geomData;
	return Data->Vertex && Data->Triangles && Data->NumTriangles;
}

/// Changes whenever a landscape piece is loaded, unloaded or replaced, or becomes drawable: right after a
/// load, some pieces have neither buffers nor vertices yet.
static UInt32 Fingerprint() {
	UInt32 Hash = 2166136261u;
	for (NiGeometry* Geo : Pieces) {
		const NiPoint3& Pos = Geo->m_worldTransform.pos;
		UInt32 Words[] = { (UInt32)Geo, (UInt32)Geo->geomData, (UInt32)(int)Pos.x, (UInt32)(int)Pos.y,
			(UInt32)(HasEngineBuffers(Geo) || HasSystemVertices(Geo)) };
		for (UInt32 Word : Words) Hash = (Hash ^ Word) * 16777619u;
	}
	return Hash;
}

/// Draws one piece from the engine's buffers, or from its vertices in system memory: the engine creates
/// the buffers on first draw, so a piece that was never in view has none yet. False if it has neither.
static bool DrawPiece(IDirect3DDevice9* Device, NiGeometry* Geo) {
	NiTriShapeData* Data = (NiTriShapeData*)Geo->geomData;
	NiGeometryBufferData* Buffers = Data->BuffData;
	D3DXMATRIX& World = TheShaderManager->ShaderConst.ShadowMap.ShadowWorld;

	TheShadowManager->CreateD3DMatrix(&World, &Geo->m_worldTransform);
	World._41 = Geo->m_worldTransform.pos.x - BakedCenter[0];
	World._42 = Geo->m_worldTransform.pos.y - BakedCenter[1];
	World._43 = Geo->m_worldTransform.pos.z - BakedCenter[2] - kSink;

	if (HasEngineBuffers(Geo)) {
		TheRenderManager->PackGeometryBuffer(Buffers, Data, NULL, Geo->shader->ShaderDeclaration);
		TheShadowManager->SetupGeoStreams(Buffers);
		TheShadowManager->ShadowMapVertex->SetCT();
		TheShadowManager->ShadowMapPixel->SetCT();
		TheShadowManager->DrawGeoArrays(Buffers, Buffers->PrimitiveType, Buffers->VertCount);
		return true;
	}
	if (!HasSystemVertices(Geo)) return false;
	TheRenderManager->renderState->SetFVF(D3DFVF_XYZ, false);
	TheShadowManager->ShadowMapVertex->SetCT();
	TheShadowManager->ShadowMapPixel->SetCT();
	return SUCCEEDED(Device->DrawIndexedPrimitiveUP(D3DPT_TRIANGLELIST, 0, Data->Vertices, Data->NumTriangles,
		Data->Triangles, D3DFMT_INDEX16, Data->Vertex, sizeof(NiPoint3)));
}

static void Bake(IDirect3DDevice9* Device) {
	NiDX9RenderState* RenderState = TheRenderManager->renderState;
	ShaderConstants& Const = TheShaderManager->ShaderConst;
	D3DVIEWPORT9 Viewport = { 0, 0, MapSize, MapSize, 0.0f, 1.0f };

	BuildProjection(BakedLight, BakedRadius, Const.ShadowMap.ShadowViewProj.m);
	Const.ShadowMap.FarTerrainTransform = Const.ShadowMap.ShadowViewProj;
	MakeWorldSpace(BakedCenter, Const.ShadowMap.FarTerrainTransform.m);
	Const.Shadow.Data.x = 0.0f;
	Const.Shadow.Data.y = 0.0f;

	Device->SetRenderTarget(0, MapSurface);
	Device->SetDepthStencilSurface(MapDepth);
	Device->SetViewport(&Viewport);
	Device->Clear(0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, D3DXCOLOR(1.0f, 1.0f, 1.0f, 1.0f), 1.0f, 0);
	RenderState->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE, 0);
	RenderState->SetRenderState(D3DRS_ZWRITEENABLE, 1, 0);
	RenderState->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE, 0);
	RenderState->SetRenderState(D3DRS_ALPHABLENDENABLE, 0, 0);
	RenderState->SetVertexShader(TheShadowManager->ShadowMapVertexShader, false);
	RenderState->SetPixelShader(TheShadowManager->ShadowMapPixelShader, false);

	UInt32 Drawn = 0;
	Device->BeginScene();
	for (NiGeometry* Geo : Pieces) Drawn += DrawPiece(Device, Geo);
	Device->EndScene();

	static UInt32 LoggedPieces = 0xFFFFFFFF, LoggedDrawn = 0xFFFFFFFF;
	if (LoggedPieces != Pieces.size() || LoggedDrawn != Drawn) {
		LoggedPieces = Pieces.size();
		LoggedDrawn = Drawn;
		Logger::Log("[FarTerrain] shadow map drawn: %u of %u landscape pieces", LoggedDrawn, LoggedPieces);
	}
}

namespace FarTerrainShadow {

	void Create(IDirect3DDevice9* Device) {
		Disable();
		D3DXMatrixIdentity(&TheShaderManager->ShaderConst.ShadowMap.FarTerrainTransform);
		MapSize = TheSettingManager->SettingsShadows.FarTerrain.ShadowMapSize;
		if (!MapSize) return;
		if (FAILED(Device->CreateTexture(MapSize, MapSize, 1, D3DUSAGE_RENDERTARGET, D3DFMT_R32F, D3DPOOL_DEFAULT, &MapTexture, NULL)) ||
			FAILED(MapTexture->GetSurfaceLevel(0, &MapSurface)) ||
			FAILED(Device->CreateDepthStencilSurface(MapSize, MapSize, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, true, &MapDepth, NULL))) {
			Logger::Log("[FarTerrain] shadow map allocation FAILED (size %u)", MapSize);
			if (MapSurface) { MapSurface->Release(); MapSurface = NULL; }
			if (MapTexture) { MapTexture->Release(); MapTexture = NULL; }
		}
	}

	IDirect3DTexture9* Texture() {
		return MapTexture;
	}

	void Disable() {
		TheShaderManager->ShaderConst.ShadowMap.FarTerrainData = D3DXVECTOR4(0.0f, 0.0f, 0.0f, 0.0f);
	}

	void Update(IDirect3DDevice9* Device) {
		Disable();
		const SettingsShadowStruct::FarTerrainStruct& Settings = TheSettingManager->SettingsShadows.FarTerrain;
		const D3DXVECTOR4& LightDir = TheShaderManager->ShaderConst.ShadowMap.ShadowLightDir;
		float Strength = Settings.Strength * HorizonFade(LightDir.z);
		if (!MapTexture || Strength <= 0.0f || !TheSettingManager->SettingsMain.Effects.VolumetricLight) return;
		if (!TheShadowManager->ShadowMapVertexShader || !TheShadowManager->ShadowMapPixelShader) return;
		if (!Player->GetWorldSpace()) return;

		Pieces.clear();
		CollectPieces(Tes->LODRoot);
		if (Pieces.empty()) return;

		UInt32 Loaded = Fingerprint();
		float Position[3] = { Player->pos.x, Player->pos.y, Player->pos.z };
		float Light[3] = { LightDir.x, LightDir.y, LightDir.z };
		if (!Baked || Loaded != BakedFingerprint || Settings.ShadowMapRadius != BakedRadius ||
			IsStale(BakedCenter, BakedLight, Position, Light, BakedRadius)) {
			memcpy(BakedCenter, Position, sizeof(BakedCenter));
			memcpy(BakedLight, Light, sizeof(BakedLight));
			BakedRadius = Settings.ShadowMapRadius;
			BakedFingerprint = Loaded;
			Bake(Device);
			Baked = true;
		}
		TheShaderManager->ShaderConst.ShadowMap.FarTerrainData.x = Strength;
	}

}
