#include "DistantLand.h"

static const void*	kVftNiNode		= (void*)0x00A7E38C;
static const void*	kVftNiTriShape	= (void*)0x00A7ED5C;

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

/// Draws one piece from the engine's buffers, or from its vertices in system memory: the engine creates
/// the buffers on first draw, so a piece that was never in view has none yet. False if it has neither.
static bool DrawPiece(IDirect3DDevice9* Device, NiGeometry* Geo, const float Center[3], float Sink) {
	NiTriShapeData* Data = (NiTriShapeData*)Geo->geomData;
	NiGeometryBufferData* Buffers = Data->BuffData;
	D3DXMATRIX& World = TheShaderManager->ShaderConst.ShadowMap.ShadowWorld;

	TheShadowManager->CreateD3DMatrix(&World, &Geo->m_worldTransform);
	World._41 = Geo->m_worldTransform.pos.x - Center[0];
	World._42 = Geo->m_worldTransform.pos.y - Center[1];
	World._43 = Geo->m_worldTransform.pos.z - Center[2] - Sink;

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

namespace DistantLand {

	const std::vector<NiGeometry*>& Collect() {
		Pieces.clear();
		CollectPieces(Tes->LODRoot);
		return Pieces;
	}

	UInt32 Fingerprint() {
		UInt32 Hash = 2166136261u;
		for (NiGeometry* Geo : Pieces) {
			const NiPoint3& Pos = Geo->m_worldTransform.pos;
			UInt32 Words[] = { (UInt32)Geo, (UInt32)Geo->geomData, (UInt32)(int)Pos.x, (UInt32)(int)Pos.y,
				(UInt32)(HasEngineBuffers(Geo) || HasSystemVertices(Geo)) };
			for (UInt32 Word : Words) Hash = (Hash ^ Word) * 16777619u;
		}
		return Hash;
	}

	UInt32 Draw(IDirect3DDevice9* Device, const float Center[3], float Sink) {
		UInt32 Drawn = 0;
		for (NiGeometry* Geo : Pieces) Drawn += DrawPiece(Device, Geo, Center, Sink);
		return Drawn;
	}

}
