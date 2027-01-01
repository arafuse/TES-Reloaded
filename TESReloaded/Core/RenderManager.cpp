#if defined(NEWVEGAS)
#define kCameraWorldTranslate 0x011F474C
#elif defined(OBLIVION)
#define kCameraWorldTranslate 0x00B3F92C
#elif defined(SKYRIM)
#define kCameraWorldTranslate 0x01B913FC
#endif
#define RESZ_CODE 0x7FA05000

/// Near distance (game units) below which NearShellEnabled = 2 turns the near shell on.
static const float NearShellAutoDistance = 10.0f;

RenderManager::ScenePass	RenderManager::CurrentPass		= RenderManager::PassFull;
bool						RenderManager::ShellActive		= false;
float						RenderManager::ShellBoundary	= 0.0f;
NearShellMath::ShellDepth	RenderManager::ShellDepth		= {};
float						RenderManager::RealNear			= 0.0f;
float						RenderManager::RealFar			= 0.0f;
int							RenderManager::ShellDraws		= 0;
D3DMATRIX					RenderManager::DepthProjMatrix	= {};

// z-row of a standard D3D projection, matching what SetupSceneCamera writes into
// Proj->_33 / Proj->_43.
static void DepthRow(float Near, float Far, float* Row33, float* Row43) {
	float InvFmN = 1.0f / (Far - Near);
	*Row33 = Far * InvFmN;
	*Row43 = -(Near * Far * InvFmN);
}

static void SetDepthRow(const NearShellMath::DepthRow& Row, D3DMATRIX* Proj) {
	Proj->_33 = Row.Row33;
	Proj->_43 = Row.Row43;
}

// Once per frame, before the scene render. Latches the frustum values we treat as the source of
// truth and decides whether the shell is worth rendering at all.
void RenderManager::UpdateNearShell() {

	NiCamera* Camera = WorldSceneGraph ? WorldSceneGraph->camera : NULL;

	ShellActive = false;
	CurrentPass = PassFull;
	ShellDraws = 0;
	// On this path RealNear/RealFar/ShellBoundary keep last frame's values;
	// harmless, as every reader is gated behind ShellActive.
	if (!Camera) return;

	RealNear = Camera->Frustum.Near;
	RealFar = Camera->Frustum.Far;
	ShellBoundary = TheSettingManager->SettingsMain.Main.NearShellBoundary;

	const UInt8 Mode = TheSettingManager->SettingsMain.Main.NearShellEnabled;
	if (Mode == 0 || (Mode == 2 && RealNear >= NearShellAutoDistance)) return;

	ShellActive = RealNear > 0.0f && RealNear < ShellBoundary && ShellBoundary < RealFar;

	if (ShellActive) ShellDepth = NearShellMath::ComputeShellDepth(RealNear, ShellBoundary);

}

// Switches the camera into a pass. Frustum only - the depth range is deliberately never touched;
// leaving it alone is what keeps the far pass byte-identical to vanilla.
void RenderManager::ApplyPass(ScenePass Pass) {

	NiCamera* Camera = WorldSceneGraph ? WorldSceneGraph->camera : NULL;

	// Before the null check: if the camera vanished mid-scene, a stale PassNear
	// would keep stamping (n, M) into later draws, water reflection included.
	CurrentPass = Pass;
	if (!Camera) return;

	float Near = RealNear;
	float Far = RealFar;

	if (Pass == PassFar)
		Near = ShellBoundary;
	else if (Pass == PassNear)
		Far = ShellDepth.Far;

	Camera->Frustum.Near = Near;
	Camera->Frustum.Far = Far;

	// NearDepth/DepthRange are the view-space near and (far - near), not the
	// viewport depth range; keep them consistent with the pass.
	TheRenderManager->NearDepth = Near;
	TheRenderManager->DepthRange = Far - Near;

	// Also write the depth row here: this restores (n, F) when the shell ends,
	// as nothing rebuilds projMatrix before the first-person re-render and
	// StampPassProjection is inert at PassFull.
	if (Pass == PassNear)
		SetDepthRow(ShellDepth.Raster, &TheRenderManager->projMatrix);
	else
		DepthRow(Near, Far, &TheRenderManager->projMatrix._33, &TheRenderManager->projMatrix._43);

}

// Writes the pass's projection depth row. Called per draw because the engine may rebuild projMatrix
// from the frustum, which cannot express the shell's row (NearShellMath.h). INERT at PassFull: outside the
// two passes the engine, ShadowManager and the off-screen water-reflection render own their own
// cameras and matrices, and writing the main camera's depth row into them corrupts the result.
// (ApplyPass writes the pass's row once at each pass boundary; that is where the real (n, F) row is
// restored when the shell ends.)
//
// At PassNear this row is the shell's, but any raw shader that samples TESR_DepthBuffer during the shell
// is reading the FAR pass's resolve, which is encoded (M, F). One matrix cannot serve both: the
// shell MUST rasterise from n (an (M, F) row puts every shell vertex behind the near plane and
// nothing draws at all - measured, via a since-removed NearShellDebug probe, as near water vanishing
// entirely), and TESR_ProjectionTransform is a live pointer to this same matrix. Depth-buffer
// consumers therefore read TESR_DepthProjectionTransform (DepthProjMatrix) instead, which always
// carries the buffer's own encoding. See SetupSceneCamera.
void RenderManager::StampPassProjection(D3DMATRIX* Proj, bool DepthTested) {

	if (!ShellActive) return;

	if (CurrentPass == PassFar)
		DepthRow(ShellBoundary, RealFar, &Proj->_33, &Proj->_43);
	else if (CurrentPass == PassNear)
		SetDepthRow(DepthTested ? ShellDepth.Raster : ShellDepth.Clipped, Proj);

}

void RenderManager::SetupShellDepthCamera() {

	ScenePass Pass = CurrentPass;
	CurrentPass = PassFull;
	SetupSceneCamera();
	CurrentPass = Pass;
	if (ShellActive) SetDepthRow(ShellDepth.Decode, &DepthProjMatrix);

}

void RenderManager::GetSceneCameraData() {

	NiCamera* Camera = WorldSceneGraph->camera;

	if (Camera) {
		NiMatrix33* WorldRotate = &Camera->m_worldTransform.rot;
		NiPoint3* WorldTranslate = &Camera->m_worldTransform.pos;

		CameraForward.x = WorldRotate->data[0][0];
		CameraForward.y = WorldRotate->data[1][0];
		CameraForward.z = WorldRotate->data[2][0];
		CameraPosition.x = WorldTranslate->x;
		CameraPosition.y = WorldTranslate->y;
		CameraPosition.z = WorldTranslate->z;
	}

}

// Apparent size of a world bound, as its half-extent in normalised device coordinates on each
// axis - 1.0 spans half the viewport. Multiply the two for a share of screen area. Used to cull
// objects too small on screen to be worth drawing into an offscreen pass.
//
// MUST stay a function of camera POSITION only, never of camera orientation. The engine's
// projection is Proj._11 = 2 / (Right - Left) with _34 = 1 (see SetupSceneCamera), so the frustum
// extents are measured at unit distance and tan(hfov/2) is (Right - Left) / 2; a bound of radius R
// at distance d therefore covers R / d / tan(hfov/2) of the half-viewport. Distance, not the depth
// along the camera's forward axis: a forward-axis projection is d * cos(theta), which changes as
// the camera pans over a stationary object and sends the size to infinity as theta approaches a
// right angle, so objects off to the side escape the cull and then pop as they swing forward.
//
// llde/TESReloaded10's version of this helper projects the bound offset onto ITSELF, making its
// "distance" the SQUARED distance, so its sizes fall off as 1/d^2 and its thresholds are not
// comparable to these. It is rotation-invariant, though, which is the property that matters most
// here and the one worth keeping.
void RenderManager::GetScreenSpaceBoundSize(NiPoint2* BoundSize, NiBound* Bound, NiCamera* Camera, float ZeroTolerance) {

	NiPoint3* WorldTranslate = &Camera->m_worldTransform.pos;
	NiPoint3 BoundPos = { Bound->Center.x - WorldTranslate->x, Bound->Center.y - WorldTranslate->y, Bound->Center.z - WorldTranslate->z };
	float ViewDistSq = BoundPos * BoundPos;
	float Ratio = Bound->Radius;

	// On top of the camera: no meaningful size, and a caller thresholding on "too small" must not
	// cull it. An orthographic camera has no distance falloff at all.
	if (!Camera->Frustum.Ortho) {
		if (ViewDistSq < ZeroTolerance) {
			BoundSize->x = FLT_MAX;
			BoundSize->y = FLT_MAX;
			return;
		}
		Ratio /= sqrt(ViewDistSq);
	}

	BoundSize->x = Ratio * 2.0f / (Camera->Frustum.Right - Camera->Frustum.Left);
	BoundSize->y = Ratio * 2.0f / (Camera->Frustum.Top - Camera->Frustum.Bottom);

}

void RenderManager::SetupSceneCamera() {

	NiCamera* Camera = WorldSceneGraph->camera;

	if (Camera) {
		NiPoint3 Forward = { 0.0f, 0.0f, 0.0f };
		NiPoint3 Up = { 0.0f, 0.0f, 0.0f };
		NiPoint3 Right = { 0.0f, 0.0f, 0.0f };
		NiPoint3* CameraWorldTranslate = (NiPoint3*)kCameraWorldTranslate;
		D3DMATRIX* World = &TheRenderManager->worldMatrix;
		D3DMATRIX* View = &TheRenderManager->viewMatrix;
		D3DMATRIX* InvView = &TheRenderManager->invViewMatrix;
		D3DMATRIX* Proj = &TheRenderManager->projMatrix;
		D3DXMATRIX JitterProj;
		D3DXMATRIX InvProj;
		NiMatrix33* WorldRotate = &Camera->m_worldTransform.rot;
		NiPoint3* WorldTranslate = &Camera->m_worldTransform.pos;
		NiFrustum* Frustum = &Camera->Frustum;
		float RmL = Frustum->Right - Frustum->Left;
		float RpL = Frustum->Right + Frustum->Left;
		float TmB = Frustum->Top - Frustum->Bottom;
		float TpB = Frustum->Top + Frustum->Bottom;
		float InvFmN = 1.0f / (Frustum->Far - Frustum->Near);
		NiPoint3 CameraLocation = *(NiPoint3*)0x00B3F9A8;

		memcpy(CameraWorldTranslate, WorldTranslate, 0x0C);

		Forward.x = WorldRotate->data[0][0];
		Forward.y = WorldRotate->data[1][0];
		Forward.z = WorldRotate->data[2][0];
		Up.x = WorldRotate->data[0][1];
		Up.y = WorldRotate->data[1][1];
		Up.z = WorldRotate->data[2][1];
		Right.x = WorldRotate->data[0][2];
		Right.y = WorldRotate->data[1][2];
		Right.z = WorldRotate->data[2][2];

		// We set up the world matrix always to default (image space) because we use it only in image space shaders
		World->_11 = 1.0f;
		World->_12 = 0.0f;
		World->_13 = 0.0f;
		World->_14 = 0.0f;
		World->_21 = 0.0f;
		World->_22 = 1.0f;
		World->_23 = 0.0f;
		World->_24 = 0.0f;
		World->_31 = 0.0f;
		World->_32 = 0.0f;
		World->_33 = 1.0f;
		World->_34 = 0.0f;
		World->_41 = -WorldTranslate->x;
		World->_42 = -WorldTranslate->y;
		World->_43 = -WorldTranslate->z;
		World->_44 = 1.0f;

		View->_11 = Right.x;
		View->_12 = Up.x;
		View->_13 = Forward.x;
		View->_14 = 0.0f;
		View->_21 = Right.y;
		View->_22 = Up.y;
		View->_23 = Forward.y;
		View->_24 = 0.0f;
		View->_31 = Right.z;
		View->_32 = Up.z;
		View->_33 = Forward.z;
		View->_34 = 0.0f;
		View->_41 = -(Right * CameraLocation);
		View->_42 = -(Up * CameraLocation);
		View->_43 = -(Forward * CameraLocation);
		View->_44 = 1.0f;

		InvView->_11 = Right.x;
		InvView->_12 = Right.y;
		InvView->_13 = Right.z;
		InvView->_14 = 0.0f;
		InvView->_21 = Up.x;
		InvView->_22 = Up.y;
		InvView->_23 = Up.z;
		InvView->_24 = 0.0f;
		InvView->_31 = Forward.x;
		InvView->_32 = Forward.y;
		InvView->_33 = Forward.z;
		InvView->_34 = 0.0f;
		InvView->_41 = CameraLocation.x;
		InvView->_42 = CameraLocation.y;
		InvView->_43 = CameraLocation.z;
		InvView->_44 = 1.0f;

		Proj->_11 = 2.0f / RmL;
		Proj->_12 = 0.0f;
		Proj->_13 = 0.0f;
		Proj->_14 = 0.0f;
		Proj->_21 = 0.0f;
		Proj->_22 = 2.0f / TmB;
		Proj->_23 = 0.0f;
		Proj->_24 = 0.0f;
		Proj->_31 = -RpL / RmL;
		Proj->_32 = -TpB / TmB;
		Proj->_33 = Frustum->Far * InvFmN;
		Proj->_34 = 1.0f;
		Proj->_41 = 0.0f;
		Proj->_42 = 0.0f;
		Proj->_43 = -(Frustum->Near * Frustum->Far * InvFmN);
		Proj->_44 = 0.0f;

		// TESR_DepthBuffer is the far pass's resolve, encoded (M, F). At PassFull
		// (post-processing, shadow-map setup) republish that depth row so this matrix
		// and the inverses derived from it agree with the buffer.
		if (ShellActive && CurrentPass == PassFull)
			DepthRow(ShellBoundary, RealFar, &Proj->_33, &Proj->_43);

		// Decodes TESR_DepthBuffer: projMatrix with the buffer's (M, F) depth row,
		// which differs from projMatrix itself during PassNear.
		DepthProjMatrix = *Proj;
		if (ShellActive)
			DepthRow(ShellBoundary, RealFar, &DepthProjMatrix._33, &DepthProjMatrix._43);

		memcpy(&JitterProj, (D3DXMATRIX*)Proj, sizeof(JitterProj));
		JitterProj._31 += TheShaderManager->ShaderConst.Jitter.x;
		JitterProj._32 += TheShaderManager->ShaderConst.Jitter.y;
		D3DXMatrixInverse(&InvProj, NULL, &JitterProj);
		InvViewProjMatrix = InvProj * invViewMatrix;

		WorldViewProjMatrix = worldMatrix * viewMatrix * projMatrix;

		CameraForward.x = Forward.x;
		CameraForward.y = Forward.y;
		CameraForward.z = Forward.z;
		CameraPosition.x = WorldTranslate->x;
		CameraPosition.y = WorldTranslate->y;
		CameraPosition.z = WorldTranslate->z;
	}

}

void RenderManager::SetSceneGraph() {

	FrameProfiler::Scope ProfileScope(FrameProfiler::Buck_SetSceneGraph);

	float FoV = TheSettingManager->SettingsMain.Main.FoV;
	float DefaultFov = TheSettingManager->DefaultFov;

	if (Player->worldFoV < FoV && Player->worldFoV != DefaultFov) {
		FoV = Player->worldFoV;
	}

	FirstPersonView = !Player->IsThirdPersonView(TheSettingManager->SettingsMain.CameraMode.Enabled, FirstPersonView);
	Player->SetFoV(WorldSceneGraph, SettingWorldFoV, Setting1stPersonFoV, &FoV, MenuManager->IsActive(Menu::MenuType::kMenuType_None));
	TheShaderManager->ShaderConst.ReciprocalResolution.w = FoV;
	if (TheSettingManager->SettingsMain.CameraMode.Enabled) {
		float FarPlaneDistance = WorldSceneGraph->GetFarPlaneDistance();
		if (FirstPersonView && *SettingNearDistance != TheSettingManager->SettingsMain.CameraMode.NearDistanceFirst) {
			*SettingNearDistance = TheSettingManager->SettingsMain.CameraMode.NearDistanceFirst;
			WorldSceneGraph->camera->Frustum.Near = *SettingNearDistance;
			WorldSceneGraph->camera->MaxFarNearRatio = FarPlaneDistance / *SettingNearDistance;
		}
		else if (!FirstPersonView && *SettingNearDistance != TheSettingManager->SettingsMain.CameraMode.NearDistanceThird) {
			*SettingNearDistance = TheSettingManager->SettingsMain.CameraMode.NearDistanceThird;
			WorldSceneGraph->camera->Frustum.Near = *SettingNearDistance;
			WorldSceneGraph->camera->MaxFarNearRatio = FarPlaneDistance / *SettingNearDistance;
		}
	}

	UpdateNearShell();

}

void RenderManager::Initialize() {

	IDirect3D9* D3D;
	D3DDISPLAYMODE currentDisplayMode;

	Logger::Log("Extending the render manager...");
	CameraForward.x = CameraForward.y = CameraForward.z = CameraForward.w = 0.0f;
	CameraPosition.x = CameraPosition.y = CameraPosition.z = CameraPosition.w = 0.0f;
	BackBuffer = NULL;
	DepthSurface = NULL;
	DepthTexture = NULL;
	DepthTexturePreWater = NULL;
	DepthTextureINTZ = NULL;
	SaveGameScreenShotRECT = { 0, 0, 256, 144 };
	IsSaveGameScreenShot = false;
	FirstPersonView = false;
	device->CreateTexture(width, height, 1, D3DUSAGE_DEPTHSTENCIL, (D3DFORMAT)MAKEFOURCC('I','N','T','Z'), D3DPOOL_DEFAULT, &DepthTexture, NULL);
	device->CreateTexture(width, height, 1, D3DUSAGE_DEPTHSTENCIL, (D3DFORMAT)MAKEFOURCC('I','N','T','Z'), D3DPOOL_DEFAULT, &DepthTexturePreWater, NULL);
	device->GetDirect3D(&D3D);
	D3D->GetAdapterDisplayMode(D3DADAPTER_DEFAULT, &currentDisplayMode);
	RESZ = D3D->CheckDeviceFormat(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, currentDisplayMode.Format, D3DUSAGE_RENDERTARGET, D3DRTYPE_SURFACE, (D3DFORMAT)MAKEFOURCC('R','E','S','Z')) == D3D_OK;
	if (RESZ)
		Logger::Log("AMD/Intel detected: RESZ supported.");
	else if (NvAPI_Initialize() == NVAPI_OK)
		Logger::Log("NVIDIA detected: NVAPI supported.");
	else
		Logger::Log("ERROR: Cannot initialize the render manager. Graphics device not supported.");
	if (TheSettingManager->SettingsMain.Main.AnisotropicFilter >= 2) device->SetSamplerState(0, D3DSAMP_MAXANISOTROPY, TheSettingManager->SettingsMain.Main.AnisotropicFilter);
#if defined(OBLIVION)
	if (*SettingHDR == 1 && *SettingMultiSample >= 2) {
		Ni2DBuffer* Buffer = (Ni2DBuffer*)MemoryAlloc(0x14); *(void**)Buffer = (void*)0x00A8098C; Buffer->m_uiRefCount = 1;
		NiDX92DBufferData* BufferData = (NiDX92DBufferData*)MemoryAlloc(0x10); *(void**)BufferData = (void*)0x00A89818; BufferData->m_uiRefCount = 1; BufferData->ParentData = Buffer;
		Buffer->width = width;
		Buffer->height = height;
		Buffer->data = BufferData;
		device->CreateRenderTarget(width, height, D3DFMT_A16B16G16R16F, (D3DMULTISAMPLE_TYPE)(*SettingMultiSample), 0, false, &BufferData->Surface, NULL);
		defaultRTGroup->RenderTargets[1] = Buffer;
		BackBuffer = defaultRTGroup->RenderTargets[0]->data->Surface;
	}
#endif
}

void RenderManager::ResolveDepthBuffer() {
	ResolveDepthInto(DepthTexture);
}

void RenderManager::ResolvePreWaterDepthBuffer() {
	if (DepthTexturePreWater) ResolveDepthInto(DepthTexturePreWater);
}

void RenderManager::ResolveDepthInto(IDirect3DTexture9* Target) {

	if (RESZ) {
		IDirect3DBaseTexture9 *pCurrTX = NULL;
		IDirect3DVertexShader9 *pCurrVS = NULL;
		IDirect3DPixelShader9 *pCurrPS = NULL;
		IDirect3DVertexBuffer9 *pCurrVX = NULL;
		UINT32 dCurrVO;
		UINT32 dCurrVS;
		DWORD dCurrZE;
		DWORD dCurrZW;
		DWORD dCurrCW;
		DWORD dCurrFVF;
		IDirect3DVertexDeclaration9* pCurrDecl = nullptr;

		D3DXVECTOR3 vDummyPoint(0.0f, 0.0f, 0.0f);
		device->GetFVF(&dCurrFVF);
		device->GetVertexDeclaration(&pCurrDecl);

		device->GetTexture(0, &pCurrTX);
		device->GetVertexShader(&pCurrVS);
		device->GetPixelShader(&pCurrPS);
		device->GetStreamSource(0, &pCurrVX, &dCurrVO, &dCurrVS);

		device->GetRenderState(D3DRS_ZENABLE, &dCurrZE);
		device->GetRenderState(D3DRS_ZWRITEENABLE, &dCurrZW);
		device->GetRenderState(D3DRS_COLORWRITEENABLE, &dCurrCW);
		device->SetVertexShader(NULL);
		device->SetPixelShader(NULL);
		device->SetFVF(D3DFVF_XYZ);
		device->SetTexture(0, Target);
		device->SetRenderState(D3DRS_ZENABLE, FALSE);
		device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
		device->SetRenderState(D3DRS_COLORWRITEENABLE, NULL);
		device->DrawPrimitiveUP(D3DPT_POINTLIST, 1, vDummyPoint, sizeof(D3DXVECTOR3));
		device->SetRenderState(D3DRS_ZENABLE, dCurrZE);
		device->SetRenderState(D3DRS_ZWRITEENABLE, dCurrZW);
		device->SetRenderState(D3DRS_COLORWRITEENABLE, dCurrCW);
		device->SetRenderState(D3DRS_POINTSIZE, RESZ_CODE);
		device->SetRenderState(D3DRS_POINTSIZE, NULL);

		device->SetFVF(dCurrFVF);
		device->SetVertexDeclaration(pCurrDecl);
		device->SetTexture(0, pCurrTX);
		device->SetVertexShader(pCurrVS);
		device->SetPixelShader(pCurrPS);
		device->SetStreamSource(0, pCurrVX, dCurrVO, dCurrVS);

		if (pCurrTX) pCurrTX->Release();
		if (pCurrVX) pCurrVX->Release();
		if (pCurrVS) pCurrVS->Release();
		if (pCurrPS) pCurrPS->Release();
		if (pCurrDecl) pCurrDecl->Release();
	}
	else {
		if (!DepthSurface) {
			D3DSURFACE_DESC desc;
			device->GetDepthStencilSurface(&DepthSurface);
			DepthSurface->GetDesc(&desc);
			if (desc.Format == (D3DFORMAT)MAKEFOURCC('I','N','T','Z')) {
				void *Container = NULL;
				DepthSurface->GetContainer(IID_IDirect3DTexture9, &Container);
				DepthTextureINTZ = (IDirect3DTexture9*)Container;
				NvAPI_D3D9_RegisterResource(DepthTextureINTZ);
			}
			else
				NvAPI_D3D9_RegisterResource(DepthSurface);
			NvAPI_D3D9_RegisterResource(DepthTexture);
			NvAPI_D3D9_RegisterResource(DepthTexturePreWater);
		}
		if (!DepthTextureINTZ)
			NvAPI_D3D9_StretchRectEx(device, DepthSurface, NULL, Target, NULL, D3DTEXF_NONE);
		else
			NvAPI_D3D9_StretchRectEx(device, DepthTextureINTZ, NULL, Target, NULL, D3DTEXF_NONE);
	}

}