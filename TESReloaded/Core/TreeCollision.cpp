#include "TreeCollision.h"
#include "GrassTrail.h"
#include "BarkParallax.h"

static const UInt32 kBranchShaderVtable				= 0x00A9459C; // SpeedTreeBranchShader
static const UInt32 kSetupTransformationsSlot		= 0x34;       // vtable slot 13; the batch loop calls it once per tree
static const UInt32 kLeafUpdatePipeline				= 0x007F0BC0; // SpeedTreeLeafShader UpdatePipeline body, called once per tree
static const void*	VFTBSTreeNode					= (void*)0x00A65854;
static const UInt32 kTreeCollisionRegister			= 240;
static const int	kTreeNodeMaxDepth				= 6;

class TreeCollisionHook {
public:
	UInt32 TrackBranchSetupTransformations(NiGeometry*, NiSkinInstance*, NiSkinPartition::Partition*, NiGeometryBufferData*, NiPropertyState*, NiDynamicEffectState*, NiTransform*, NiBound*);
	UInt32 TrackLeafUpdatePipeline(NiGeometry*, NiSkinInstance*, NiGeometryBufferData*, NiPropertyState*, NiDynamicEffectState*, NiTransform*, NiBound*);
};

UInt32 (__thiscall TreeCollisionHook::* BranchSetupTransformations)(NiGeometry*, NiSkinInstance*, NiSkinPartition::Partition*, NiGeometryBufferData*, NiPropertyState*, NiDynamicEffectState*, NiTransform*, NiBound*);
UInt32 (__thiscall TreeCollisionHook::* TrackBranchSetupTransformations)(NiGeometry*, NiSkinInstance*, NiSkinPartition::Partition*, NiGeometryBufferData*, NiPropertyState*, NiDynamicEffectState*, NiTransform*, NiBound*);
UInt32 TreeCollisionHook::TrackBranchSetupTransformations(NiGeometry* Geometry, NiSkinInstance* SkinInstance, NiSkinPartition::Partition* SkinPartition, NiGeometryBufferData* GeometryBufferData, NiPropertyState* PropertyState, NiDynamicEffectState* EffectState, NiTransform* WorldTransform, NiBound* WorldBound) {

	UInt32 Result = (this->*BranchSetupTransformations)(Geometry, SkinInstance, SkinPartition, GeometryBufferData, PropertyState, EffectState, WorldTransform, WorldBound);
	SetTreeCollisionConstants(Geometry, WorldTransform, true);
	BarkParallax::BindTree(Geometry);
	return Result;

}

UInt32 (__thiscall TreeCollisionHook::* LeafUpdatePipeline)(NiGeometry*, NiSkinInstance*, NiGeometryBufferData*, NiPropertyState*, NiDynamicEffectState*, NiTransform*, NiBound*);
UInt32 (__thiscall TreeCollisionHook::* TrackLeafUpdatePipeline)(NiGeometry*, NiSkinInstance*, NiGeometryBufferData*, NiPropertyState*, NiDynamicEffectState*, NiTransform*, NiBound*);
UInt32 TreeCollisionHook::TrackLeafUpdatePipeline(NiGeometry* Geometry, NiSkinInstance* SkinInstance, NiGeometryBufferData* GeometryBufferData, NiPropertyState* PropertyState, NiDynamicEffectState* EffectState, NiTransform* WorldTransform, NiBound* WorldBound) {

	UInt32 Result = (this->*LeafUpdatePipeline)(Geometry, SkinInstance, GeometryBufferData, PropertyState, EffectState, WorldTransform, WorldBound);
	SetTreeCollisionConstants(Geometry, WorldTransform, true);
	return Result;

}

static NiNode* FindTreeNode(NiGeometry* Geometry) {

	int Depth = 0;
	for (NiNode* Node = Geometry ? Geometry->m_parent : NULL; Node && Depth < kTreeNodeMaxDepth; Node = Node->m_parent, Depth++) {
		if (*(void**)Node == VFTBSTreeNode) return Node;
	}
	return NULL;

}

// Fills the c240-c243 block for one tree: rows of scale * rot with the position in w, then
// (live, push / scale^2, flatten / scale^2, scale / bound). Returns the live flag; not live = all zero.
static bool BuildTreeCollisionConstants(NiGeometry* Geometry, const NiTransform* WorldTransform, bool Active, D3DXVECTOR4* Constants) {

	memset(Constants, 0, sizeof(D3DXVECTOR4) * 4);

	SettingsGrassStruct* Settings = &TheSettingManager->SettingsGrass;
	bool Eligible = Active && Settings->CollisionEnabled && Settings->TreeCollision && Player && WorldTransform && WorldTransform->scale > 0.0f && GrassTrail::ShrubEnabled();
	NiNode* Tree = Eligible ? FindTreeNode(Geometry) : NULL;
	if (!Tree) return false;
	const NiBound& Bound = Tree->m_kWorldBound;
	if (Bound.Radius <= 0.0f || Bound.Radius > Settings->TreeCollisionMaxBound) return false;
	if (!GrassTrail::ShrubReaches(Bound.Center.x - Bound.Radius, Bound.Center.y - Bound.Radius, Bound.Center.x + Bound.Radius, Bound.Center.y + Bound.Radius)) return false;

	float Scale = WorldTransform->scale;
	float InvScaleSq = 1.0f / (Scale * Scale);
	const NiMatrix33& Rot = WorldTransform->rot;
	for (int Row = 0; Row < 3; Row++) {
		Constants[Row].x = Rot.data[Row][0] * Scale;
		Constants[Row].y = Rot.data[Row][1] * Scale;
		Constants[Row].z = Rot.data[Row][2] * Scale;
	}
	Constants[0].w = WorldTransform->pos.x;
	Constants[1].w = WorldTransform->pos.y;
	Constants[3].x = 1.0f;
	Constants[3].y = Settings->TreeCollisionStrength * InvScaleSq;
	Constants[3].z = Settings->TreeCollisionFlattenStrength * InvScaleSq;
	Constants[3].w = Scale / Bound.Radius;
	return true;

}

void SetTreeCollisionConstants(NiGeometry* Geometry, const NiTransform* WorldTransform, bool Active) {

	D3DXVECTOR4 Constants[4];
	BuildTreeCollisionConstants(Geometry, WorldTransform, Active, Constants);
	TheRenderManager->device->SetVertexShaderConstantF(kTreeCollisionRegister, (const float*)Constants, 4);

}

bool TreeCollisionReaches(NiGeometry* Geometry, const NiTransform* WorldTransform) {

	D3DXVECTOR4 Constants[4];
	return BuildTreeCollisionConstants(Geometry, WorldTransform, true, Constants);

}

void CreateTreeCollisionHook() {

	UInt32 Slot = kBranchShaderVtable + kSetupTransformationsSlot;
	*((UInt32*)&BranchSetupTransformations)	= *(UInt32*)Slot;
	TrackBranchSetupTransformations			= &TreeCollisionHook::TrackBranchSetupTransformations;
	// A vtable patch, not a Detour: the original is the BSShader base implementation, shared by
	// every other shader.
	SafeWrite32(Slot, *((UInt32*)&TrackBranchSetupTransformations));

	*((int*)&LeafUpdatePipeline)			= kLeafUpdatePipeline;
	TrackLeafUpdatePipeline					= &TreeCollisionHook::TrackLeafUpdatePipeline;
	DetourTransactionBegin();
	DetourUpdateThread(GetCurrentThread());
	DetourAttach(&(PVOID&)LeafUpdatePipeline, *((PVOID*)&TrackLeafUpdatePipeline));
	DetourTransactionCommit();

}
