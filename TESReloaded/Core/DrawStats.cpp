#include "Managers.h"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace DrawStats {

	namespace {

		const char* const PassNames[Pass_COUNT] = { "main pass (far pass when the shell is on)", "shell pass", "water reflection pass" };
		const char* const ClassNames[Class_COUNT] = {
			"statics", "distant LOD", "LOD trees", "land", "land LOD", "trees", "grass", "actors", "water", "other"
		};

		/// Order-dependent 64-bit mixer; collisions are negligible at ~1000 keys a frame.
		struct Mix {
			UInt64 H = 0x84222325CBF29CE4ULL;
			void Add(UInt32 V) { H ^= V; H *= 0x9E3779B97F4A7C15ULL; H ^= H >> 29; }
			void Add(const void* P) { Add((UInt32)P); }
		};

		enum Column { Col_Draws, Col_Objects, Col_GeomData, Col_Materials, Col_LightSets, Col_MatLights, Col_Groups, Col_Runs, Col_Lit, Col_COUNT };

		/// Set by NiRenderer_ReflectionPass (0x49BEF0) around the reflection map's scene walk and draws.
		UInt8* const kIsRenderingReflectionPass = (UInt8*)0x00B42CE8;

		/// Main-pass size bins: the draw's world bound diameter on screen, in pixels of screen height,
		/// against the scene camera. Bin i holds [2^(i-1), 2^i) px; bin 0 is under 1 px.
		const int SizeBinCount = 9;
		const char* const SizeBinNames[SizeBinCount] = { "<1", "1-2", "2-4", "4-8", "8-16", "16-32", "32-64", "64-128", ">=128" };
		unsigned int gFrameSizeBins[Class_COUNT][SizeBinCount] = {};
		double       gWindowSizeBins[Class_COUNT][SizeBinCount] = {};

		/// One pass/class this frame: hook calls and the distinct keys they drew with.
		struct FrameSlot {
			unsigned int Draws = 0, Runs = 0, Lit = 0;
			LONGLONG EngineTicks = 0;
			std::unordered_set<const void*> Objects, GeomData;
			std::unordered_set<UInt64> Materials, LightSets, MatLights, Groups;
		};

		/// One pass/class over the report window: per-frame values summed, plus the worst frame's draws.
		struct WindowRow {
			double       Sum[Col_COUNT] = {};
			LONGLONG     EngineTicks = 0;
			unsigned int MaxDraws = 0;
		};

		struct Roots {
			NiNode* Shadow = NULL;
			NiNode* ObjectGrid = NULL;
			NiNode* LandLOD = NULL;
			NiNode* DistantRef = NULL;
			NiNode* LODTrees = NULL;
			NiNode* LODWater = NULL;
		};

		struct PropInfo {
			bool Lighting = false;   // derives from BSShaderLightingProperty, so +0x6C is its light list
			bool SpeedTree = false;
		};

		/// One shape's draws with one surface (textures, alpha, material values) in a reference.
		struct SurfaceUse {
			const void* Object;
			UInt64 Surface;
			unsigned int Draws;
		};

		/// One reference's static draws in one pass this frame. Strict merge keys are the full material
		/// (shader programs included, so light-count variants stay apart). The loose estimate ignores the
		/// programs: one draw per surface per pass the busiest shape with that surface needed.
		struct RefFrame {
			std::string Model;
			int Ring = -1;
			int DistanceBin = 0;
			bool HasFar = false;
			unsigned int Draws = 0;
			std::vector<const void*> Objects;
			std::vector<UInt64> Strict;
			std::vector<SurfaceUse> Surfaces;

			unsigned int LooseDraws() const {
				std::unordered_map<UInt64, unsigned int> Busiest;
				for (const SurfaceUse& U : Surfaces) Busiest[U.Surface] = (std::max)(Busiest[U.Surface], U.Draws);
				unsigned int Total = 0;
				for (const auto& B : Busiest) Total += B.second;
				return Total;
			}
		};

		/// One model over the report window, per pass: references drawn, draws, and draws if merged.
		struct ModelRow {
			double Refs[Pass_COUNT] = {}, Draws[Pass_COUNT] = {}, Objects[Pass_COUNT] = {};
			double Strict[Pass_COUNT] = {}, Loose[Pass_COUNT] = {};
		};

		const int ModelRowsShown = 30;

		/// Statics by where their reference sits: the Chebyshev ring of its exterior cell around the
		/// player's cell (the last row is interiors and draws without a reference), and the camera's
		/// distance to its bound's surface.
		const int RingCount = 6;
		const char* const RingNames[RingCount] = { "0 (own)", "1", "2", "3", ">=4", "int/none" };
		const int DistanceBinCount = 6;
		const char* const DistanceBinNames[DistanceBinCount] = { "<1k", "1-2k", "2-4k", "4-8k", "8-16k", ">=16k" };
		const float ExteriorCellSize = 4096.0f;

		/// One band over the report window, per pass: references drawn, their draws, and the draws of
		/// references whose model has a loose `_far` sibling to swap to.
		struct BandRow {
			double Refs[Pass_COUNT] = {}, Draws[Pass_COUNT] = {}, FarDraws[Pass_COUNT] = {};
		};
		BandRow gRings[RingCount];
		BandRow gDistanceBins[DistanceBinCount];
		std::unordered_map<std::string, bool> gHasFar;

		FrameSlot gFrame[Pass_COUNT][Class_COUNT];
		WindowRow gWindow[Pass_COUNT][Class_COUNT];
		UInt64    gLastGroup[Pass_COUNT] = {};
		Roots     gRoots;
		bool      gRootsValid = false;
		std::unordered_map<const void*, PropInfo> gPropInfo;  // by vtable, so never stale
		std::unordered_map<std::string, unsigned int> gOtherTops;
		std::unordered_map<const NiAVObject*, TESObjectREFR*> gRefByNode;  // rebuilt every frame
		std::unordered_map<const void*, RefFrame> gRefFrame[Pass_COUNT];
		std::unordered_map<std::string, ModelRow> gModels;

		template <typename T> void InsertUnique(std::vector<T>& Values, T Value) {
			if (std::find(Values.begin(), Values.end(), Value) == Values.end()) Values.push_back(Value);
		}

		void MapCellReferences(TESObjectCELL* Cell) {
			if (!Cell) return;
			for (TList<TESObjectREFR>::Entry* Entry = &Cell->objectList.First; Entry; Entry = Entry->next) {
				TESObjectREFR* Ref = Entry->item;
				NiNode* Node = Ref ? Ref->GetNode() : NULL;
				if (Node) gRefByNode[Node] = Ref;
			}
		}

		/// Maps every loaded reference's root node to the reference, the same cell walk as OcclusionCulling.
		void MapReferences() {
			gRefByNode.clear();
			if (!Player || !Tes) return;
			if (Player->GetWorldSpace()) {
				for (UInt32 x = 0; x < *SettingGridsToLoad; x++)
					for (UInt32 y = 0; y < *SettingGridsToLoad; y++) MapCellReferences(Tes->gridCellArray->GetCell(x, y));
			}
			else {
				MapCellReferences(Player->parentCell);
			}
		}

		/// The base form's TESModel path: statics put it right after TESBoundObject, the other placeable
		/// types listed here after a TESFullName.
		const char* ModelPath(TESForm* Base) {
			if (!Base) return NULL;
			UInt32 Offset;
			switch (Base->formType) {
			case TESForm::FormType::kFormType_Stat: Offset = 0x24; break;
			case TESForm::FormType::kFormType_Activator:
			case TESForm::FormType::kFormType_Apparatus:
			case TESForm::FormType::kFormType_Book:
			case TESForm::FormType::kFormType_Container:
			case TESForm::FormType::kFormType_Door:
			case TESForm::FormType::kFormType_Ingredient:
			case TESForm::FormType::kFormType_Light:
			case TESForm::FormType::kFormType_Misc:
			case TESForm::FormType::kFormType_Flora:
			case TESForm::FormType::kFormType_Furniture:
			case TESForm::FormType::kFormType_Weapon:
			case TESForm::FormType::kFormType_SoulGem:
			case TESForm::FormType::kFormType_Key:
			case TESForm::FormType::kFormType_AlchemyItem:
			case TESForm::FormType::kFormType_SigilStone: Offset = 0x30; break;
			default: return NULL;
			}
			const BSString& Path = ((TESModel*)((UInt8*)Base + Offset))->nifPath;
			return Path.m_data && Path.m_dataLen > 4 ? Path.m_data : NULL;
		}

		/// The model label of a static draw's reference: its lower-case model path, or the base form
		/// when the path is unknown. Without a reference the draw's parent node stands in, so only siblings merge.
		std::string ModelLabel(TESObjectREFR* Ref, NiAVObject* Fallback) {
			char Buffer[64];
			if (!Ref) {
				_snprintf_s(Buffer, _TRUNCATE, "(no reference) %.40s", Fallback && Fallback->m_pcName ? Fallback->m_pcName : "?");
				return Buffer;
			}
			if (const char* Path = ModelPath(Ref->baseForm)) {
				std::string Label(Path);
				std::transform(Label.begin(), Label.end(), Label.begin(), [](char c) { return c == '/' ? '\\' : (char)tolower((unsigned char)c); });
				if (!Label.compare(0, 7, "meshes\\")) Label.erase(0, 7);
				return Label;
			}
			_snprintf_s(Buffer, _TRUNCATE, "(form %08X type %u)", Ref->baseForm ? Ref->baseForm->refID : 0, Ref->baseForm ? Ref->baseForm->formType : 0);
			return Buffer;
		}

		/// The reference whose root node holds the geometry, searched up to the loaded grid; NULL if none.
		TESObjectREFR* FindReference(NiGeometry* Geometry) {
			NiAVObject* Object = Geometry;
			for (int Depth = 0; Object && Object != gRoots.ObjectGrid && Depth < 64; Depth++, Object = Object->m_parent) {
				auto It = gRefByNode.find(Object);
				if (It != gRefByNode.end()) return It->second;
			}
			return NULL;
		}

		/// Material colors and alpha by value: merged shapes must agree on them, and the engine gives
		/// every shape its own property block even when the values match.
		UInt64 MaterialValueKey(NiPropertyState* PropertyState) {
			NiMaterialProperty* MatProp = PropertyState ? (NiMaterialProperty*)PropertyState->prop[NiProperty::kType_Material] : NULL;
			Mix M;
			if (!MatProp) return M.H;
			const UInt32* Values = (const UInt32*)&MatProp->amb;
			for (int i = 0; i < 14; i++) M.Add(Values[i]);
			return M.H;
		}

		bool NameStarts(const char* Name, const char* Prefix) {
			return Name && !strncmp(Name, Prefix, strlen(Prefix));
		}

		NiNode* ChildNamed(NiNode* Parent, const char* Name) {
			if (!Parent) return NULL;
			for (int i = 0; i < Parent->m_children.end; i++) {
				NiAVObject* Child = Parent->m_children.data[i];
				if (Child && Child->m_pcName && !strcmp(Child->m_pcName, Name)) return (NiNode*)Child;
			}
			return NULL;
		}

		/// Scene-graph anchors from memory distant-lod-scene-graph: Tes->LODRoot is the node named
		/// LandLOD, and its parent holds DistantRefLOD and LODWaterRoot.
		void ResolveRoots() {
			gRoots = Roots();
			gRootsValid = true;
			if (!Tes) return;
			gRoots.ObjectGrid = Tes->ObjectLODRoot;
			gRoots.Shadow = gRoots.ObjectGrid ? gRoots.ObjectGrid->m_parent : NULL;
			gRoots.LandLOD = Tes->LODRoot;
			NiNode* LODContainer = gRoots.LandLOD ? gRoots.LandLOD->m_parent : NULL;
			gRoots.DistantRef = ChildNamed(LODContainer, "DistantRefLOD");
			gRoots.LODWater = ChildNamed(LODContainer, "LODWaterRoot");
			gRoots.LODTrees = ChildNamed(gRoots.DistantRef, "LOD Trees");
			MapReferences();
		}

		const PropInfo& PropertyInfo(NiProperty* Prop) {
			const void* Vtbl = *(const void**)Prop;
			auto It = gPropInfo.find(Vtbl);
			if (It != gPropInfo.end()) return It->second;
			PropInfo Info;
			for (const NiRTTI* Type = Prop->GetType(); Type; Type = Type->parent) {
				if (!Type->name) continue;
				if (!strcmp(Type->name, "BSShaderLightingProperty")) Info.Lighting = true;
				if (NameStarts(Type->name, "SpeedTree")) Info.SpeedTree = true;
			}
			return gPropInfo[Vtbl] = Info;
		}

		/// The draw's light set, independent of list order; 0 when the property carries no light list.
		UInt64 LightSetKey(NiProperty* Prop) {
			BSShaderLightingProperty* Lighting = (BSShaderLightingProperty*)Prop;
			const void* Lights[32];
			int Count = 0;
			for (auto* Entry = Lighting->lights.start; Entry && Count < 32; Entry = Entry->next) Lights[Count++] = Entry->data;
			std::sort(Lights, Lights + Count);
			Mix M;
			M.Add(Lighting->lights.numItems);
			for (int i = 0; i < Count; i++) M.Add(Lights[i]);
			return M.H | 1;
		}

		/// Walks m_parent to the first known anchor; Top receives the shadow scene node's child the
		/// walk ended under when no anchor matched.
		int Classify(NiGeometry* Geometry, NiSkinInstance* SkinInstance, const char* VertexName, const char* PixelName, bool TreeProperty, const char** Top) {
			if (NameStarts(PixelName, "WATER")) return Class_Water;
			if (NameStarts(VertexName, "GRASS")) return Class_Grass;
			bool Tree = TreeProperty || NameStarts(VertexName, "ST") || NameStarts(PixelName, "ST");
			bool Skeleton = false, Block = false;
			NiAVObject* Object = Geometry;
			for (int Depth = 0; Object && Depth < 64; Depth++, Object = Object->m_parent) {
				if (Object == gRoots.LODTrees) return Class_LODTrees;
				if (Object == gRoots.DistantRef) return Class_DistantLOD;
				if (Object == gRoots.LandLOD) return Class_LandLOD;
				if (Object == gRoots.LODWater) return Class_Water;
				if (Object == gRoots.ObjectGrid) {
					if (SkinInstance || Skeleton) return Class_Actors;
					if (Block) return Class_Land;
					return Tree ? Class_Trees : Class_Statics;
				}
				if (gRoots.Shadow && Object->m_parent == gRoots.Shadow) { *Top = Object->m_pcName; break; }
				Skeleton |= NameStarts(Object->m_pcName, "Bip01");
				Block |= NameStarts(Object->m_pcName, "Block (");
			}
			if (Tree) return Class_Trees;
			if (SkinInstance || Skeleton) return Class_Actors;
			return Class_Other;
		}

		void LogTable(int Pass, double Inv, double TicksToMs) {
			Logger::Log("[FrameProfile]   -- draw census: %s (per frame; engine = nested SetupShaderPrograms CPU only) --", PassNames[Pass]);
			Logger::Log("[FrameProfile]   %-11s %7s %7s %7s %7s %7s %7s %7s %7s %5s %8s %7s %8s %8s %8s",
				"class", "draws", "maxDrw", "objects", "geoData", "mats", "lights", "mat+lt", "groups", "lit%", "engineMs", "us/draw", "drw/geo", "drw/grp", "drw/run");
			double Total[Col_COUNT] = {};
			LONGLONG TotalTicks = 0;
			for (int c = 0; c < Class_COUNT; c++) {
				const WindowRow& R = gWindow[Pass][c];
				for (int k = 0; k < Col_COUNT; k++) Total[k] += R.Sum[k];
				TotalTicks += R.EngineTicks;
				double Draws = R.Sum[Col_Draws] * Inv;
				if (Draws <= 0.0) continue;
				double Ms = R.EngineTicks * TicksToMs * Inv;
				Logger::Log("[FrameProfile]   %-11s %7.1f %7u %7.1f %7.1f %7.1f %7.1f %7.1f %7.1f %5.0f %8.4f %7.2f %8.2f %8.2f %8.2f",
					ClassNames[c], Draws, R.MaxDraws, R.Sum[Col_Objects] * Inv, R.Sum[Col_GeomData] * Inv,
					R.Sum[Col_Materials] * Inv, R.Sum[Col_LightSets] * Inv, R.Sum[Col_MatLights] * Inv, R.Sum[Col_Groups] * Inv,
					100.0 * R.Sum[Col_Lit] / R.Sum[Col_Draws], Ms, Ms * 1000.0 / Draws,
					R.Sum[Col_GeomData] > 0.0 ? R.Sum[Col_Draws] / R.Sum[Col_GeomData] : 0.0,
					R.Sum[Col_Groups] > 0.0 ? R.Sum[Col_Draws] / R.Sum[Col_Groups] : 0.0,
					R.Sum[Col_Runs] > 0.0 ? R.Sum[Col_Draws] / R.Sum[Col_Runs] : 0.0);
			}
			double Draws = Total[Col_Draws] * Inv;
			double Ms = TotalTicks * TicksToMs * Inv;
			Logger::Log("[FrameProfile]   %-11s %7.1f %7s %7.1f %7.1f %7s %7s %7s %7.1f %5s %8.4f %7.2f   (sums of per-class distinct counts)",
				"total", Draws, "", Total[Col_Objects] * Inv, Total[Col_GeomData] * Inv, "", "", "", Total[Col_Groups] * Inv, "",
				Ms, Draws > 0.0 ? Ms * 1000.0 / Draws : 0.0);
		}

		/// Whether a model has a loose `_far` sibling under Data\Meshes; BSA contents are not seen.
		bool HasFarMesh(const std::string& Model) {
			if (Model.empty() || Model[0] == '(' || Model.size() < 5) return false;
			auto It = gHasFar.find(Model);
			if (It != gHasFar.end()) return It->second;
			std::string Path = "Data\\Meshes\\" + Model.substr(0, Model.size() - 4) + "_far.nif";
			DWORD Attributes = GetFileAttributesA(Path.c_str());
			return gHasFar[Model] = Attributes != INVALID_FILE_ATTRIBUTES && !(Attributes & FILE_ATTRIBUTE_DIRECTORY);
		}

		/// Fills a new reference's ring, distance bin and `_far` availability.
		void PlaceReference(RefFrame& R, TESObjectREFR* Ref) {
			R.HasFar = HasFarMesh(R.Model);
			NiNode* Node = Ref ? Ref->GetNode() : NULL;
			NiCamera* Camera = WorldSceneGraph ? WorldSceneGraph->camera : NULL;
			if (Node && Camera) {
				NiBound* Bound = Node->GetWorldBound();
				if (Bound) {
					NiPoint3& Eye = Camera->m_worldTransform.pos;
					float Dx = Bound->Center.x - Eye.x, Dy = Bound->Center.y - Eye.y, Dz = Bound->Center.z - Eye.z;
					float Surface = sqrtf(Dx * Dx + Dy * Dy + Dz * Dz) - Bound->Radius;
					int Bin = 0;
					for (float Edge = 1024.0f; Bin < DistanceBinCount - 1 && Surface >= Edge; Edge *= 2.0f) Bin++;
					R.DistanceBin = Bin;
				}
			}
			if (!Ref || !Player || !Player->GetWorldSpace()) return;
			int Dx = abs((int)floorf(Ref->pos.x / ExteriorCellSize) - (int)floorf(Player->pos.x / ExteriorCellSize));
			int Dy = abs((int)floorf(Ref->pos.y / ExteriorCellSize) - (int)floorf(Player->pos.y / ExteriorCellSize));
			R.Ring = (std::min)((std::max)(Dx, Dy), RingCount - 2);
		}

		void LogBandTable(const char* Title, const char* const* Names, const BandRow* Rows, int Count, double Inv) {
			Logger::Log("[FrameProfile]   -- statics by %s (per frame; far = draws of references whose model has a loose _far mesh) --", Title);
			Logger::Log("[FrameProfile]   %-9s | %6s %7s %7s | %6s %7s %7s", "", "main", "", "", "refl", "", "");
			Logger::Log("[FrameProfile]   %-9s | %6s %7s %7s | %6s %7s %7s", "band", "refs", "draws", "far", "refs", "draws", "far");
			for (int i = 0; i < Count; i++) {
				const BandRow& B = Rows[i];
				if (B.Refs[Pass_Main] + B.Refs[Pass_Reflection] <= 0.0) continue;
				Logger::Log("[FrameProfile]   %-9s | %6.1f %7.1f %7.1f | %6.1f %7.1f %7.1f", Names[i],
					B.Refs[Pass_Main] * Inv, B.Draws[Pass_Main] * Inv, B.FarDraws[Pass_Main] * Inv,
					B.Refs[Pass_Reflection] * Inv, B.Draws[Pass_Reflection] * Inv, B.FarDraws[Pass_Reflection] * Inv);
			}
		}

		void LogBands(double Inv) {
			LogBandTable("cell ring around the player's cell", RingNames, gRings, RingCount, Inv);
			LogBandTable("camera distance to the bound's surface", DistanceBinNames, gDistanceBins, DistanceBinCount, Inv);
		}

		/// Right-aligns a long model path so the file name survives the column width.
		std::string Tail(const std::string& Text, size_t Width) {
			return Text.size() <= Width ? Text : "~" + Text.substr(Text.size() - (Width - 1));
		}

		/// Statics per model, ranked by main plus reflection draws: references drawn, draws, shapes drawn
		/// per reference, and the draws left if each reference merged its shapes per material.
		void LogModels(double Inv) {
			if (gModels.empty()) return;
			std::vector<std::pair<const std::string*, const ModelRow*>> Sorted;
			ModelRow Total;
			for (const auto& Entry : gModels) {
				Sorted.push_back({ &Entry.first, &Entry.second });
				for (int p = 0; p < Pass_COUNT; p++) {
					Total.Refs[p] += Entry.second.Refs[p];
					Total.Draws[p] += Entry.second.Draws[p];
					Total.Objects[p] += Entry.second.Objects[p];
					Total.Strict[p] += Entry.second.Strict[p];
					Total.Loose[p] += Entry.second.Loose[p];
				}
			}
			auto Weight = [](const ModelRow& M) { return M.Draws[Pass_Main] + M.Draws[Pass_Reflection]; };
			auto Saved = [](const ModelRow& M) {
				double Sum = 0.0;
				for (int p = 0; p < Pass_COUNT; p++) Sum += M.Draws[p] - M.Strict[p];
				return Sum;
			};
			std::sort(Sorted.begin(), Sorted.end(), [&](const auto& a, const auto& b) { return Weight(*a.second) > Weight(*b.second); });

			Logger::Log("[FrameProfile]   -- statics by model (per frame; merged = draws if each reference merged its shapes per material) --");
			Logger::Log("[FrameProfile]   %-48s | %26s | %26s | %7s %7s", "", "main pass", "water reflection", "", "");
			Logger::Log("[FrameProfile]   %-48s | %5s %6s %6s %6s | %5s %6s %6s %6s | %7s %7s",
				"model", "refs", "draws", "merged", "loose", "refs", "draws", "merged", "loose", "shp/ref", "saved");
			auto LogRow = [&](const char* Name, const ModelRow& M) {
				double Refs = M.Refs[Pass_Main] + M.Refs[Pass_Reflection];
				double Shapes = M.Objects[Pass_Main] + M.Objects[Pass_Reflection];
				Logger::Log("[FrameProfile]   %-48s | %5.1f %6.1f %6.1f %6.1f | %5.1f %6.1f %6.1f %6.1f | %7.1f %7.1f",
					Name, M.Refs[Pass_Main] * Inv, M.Draws[Pass_Main] * Inv, M.Strict[Pass_Main] * Inv, M.Loose[Pass_Main] * Inv,
					M.Refs[Pass_Reflection] * Inv, M.Draws[Pass_Reflection] * Inv, M.Strict[Pass_Reflection] * Inv, M.Loose[Pass_Reflection] * Inv,
					Refs > 0.0 ? Shapes / Refs : 0.0, Saved(M) * Inv);
			};
			double TopSaved = 0.0;
			for (size_t i = 0; i < Sorted.size() && i < (size_t)ModelRowsShown; i++) {
				LogRow(Tail(*Sorted[i].first, 48).c_str(), *Sorted[i].second);
				TopSaved += Saved(*Sorted[i].second);
			}
			LogRow("total", Total);
			double AllSaved = Saved(Total);
			Logger::Log("[FrameProfile]   %u models; the top %d hold %.0f%% of the strict saving. saved = draws - merged over all passes (shell included).",
				(unsigned int)Sorted.size(), ModelRowsShown, AllSaved > 0.0 ? 100.0 * TopSaved / AllSaved : 0.0);
			Logger::Log("[FrameProfile]   merged keeps shader programs apart (light-count variants); loose ignores them. Both need equal textures, alpha and material values.");
		}

		int SizeBin(NiGeometry* Geometry) {
			NiCamera* Camera = WorldSceneGraph ? WorldSceneGraph->camera : NULL;
			NiBound* Bound = Geometry->GetWorldBound();
			if (!Camera || !Bound || !TheRenderManager) return SizeBinCount - 1;
			NiPoint2 Size = { 0.0f, 0.0f };
			TheRenderManager->GetScreenSpaceBoundSize(&Size, Bound, Camera);
			float Pixels = Size.y * (float)TheRenderManager->height;
			int Bin = 0;
			for (float Edge = 1.0f; Bin < SizeBinCount - 1 && Pixels >= Edge; Edge *= 2.0f) Bin++;
			return Bin;
		}

		void LogSizeBins(double Inv) {
			Logger::Log("[FrameProfile]   -- main-pass draws by bound diameter on screen (px of screen height; per frame) --");
			std::string Line = "[FrameProfile]   class      ";
			char Buffer[48];
			for (int b = 0; b < SizeBinCount; b++) {
				_snprintf_s(Buffer, _TRUNCATE, " %7s", SizeBinNames[b]);
				Line += Buffer;
			}
			Logger::Log("%s", Line.c_str());
			for (int c = 0; c < Class_COUNT; c++) {
				double Draws = 0.0;
				for (int b = 0; b < SizeBinCount; b++) Draws += gWindowSizeBins[c][b];
				if (Draws <= 0.0) continue;
				_snprintf_s(Buffer, _TRUNCATE, "[FrameProfile]   %-11s", ClassNames[c]);
				Line = Buffer;
				for (int b = 0; b < SizeBinCount; b++) {
					_snprintf_s(Buffer, _TRUNCATE, " %7.1f", gWindowSizeBins[c][b] * Inv);
					Line += Buffer;
				}
				Logger::Log("%s", Line.c_str());
			}
		}
	}

	int Record(void* Shader, NiGeometry* Geometry, NiSkinInstance* SkinInstance, NiPropertyState* PropertyState,
		NiD3DPass* ShaderPass, NiD3DVertexShaderEx* VertexShader, NiD3DPixelShaderEx* PixelShader) {

		if (!FrameProfiler::Active || !Geometry) return -1;
		int Pass = *kIsRenderingReflectionPass ? Pass_Reflection :
			TheShaderManager->InMainScenePass ? Pass_Main :
			RenderManager::CurrentPass == RenderManager::PassNear ? Pass_Shell : -1;
		if (Pass < 0) return -1;
		if (!gRootsValid) ResolveRoots();

		const char* VertexName = VertexShader ? VertexShader->ShaderName : NULL;
		const char* PixelName = PixelShader ? PixelShader->ShaderName : NULL;
		NiProperty* LightingProp = PropertyState ? PropertyState->prop[NiProperty::kType_Lighting] : NULL;
		PropInfo Info = LightingProp ? PropertyInfo(LightingProp) : PropInfo();

		const char* Top = NULL;
		int Class = Classify(Geometry, SkinInstance, VertexName, PixelName, Info.SpeedTree, &Top);
		if (Class == Class_Other) gOtherTops[Top ? Top : "(no anchor)"]++;
		if (Pass == Pass_Main) gFrameSizeBins[Class][SizeBin(Geometry)]++;

		Mix Material, Surface;
		Material.Add(Shader);
		Material.Add(VertexShader);
		Material.Add(PixelShader);
		Surface.Add(LightingProp ? *(const void**)LightingProp : NULL);
		NiAlphaProperty* Alpha = PropertyState ? (NiAlphaProperty*)PropertyState->prop[NiProperty::kType_Alpha] : NULL;
		Surface.Add(Alpha ? (UInt32)Alpha->flags | ((UInt32)Alpha->alphaTestRef << 16) : 0xFFFFFFFF);
		if (ShaderPass) {
			for (int i = 0; i < ShaderPass->Stages.end && i < 16; i++) {
				NiD3DTextureStage* Stage = ShaderPass->Stages.data[i];
				Surface.Add(Stage ? Stage->Texture : NULL);
			}
		}
		Material.Add((UInt32)Surface.H);
		Material.Add((UInt32)(Surface.H >> 32));

		if (Class == Class_Statics) {
			TESObjectREFR* Ref = FindReference(Geometry);
			const void* Key = Ref ? (const void*)Ref : (const void*)Geometry->m_parent;
			auto Inserted = gRefFrame[Pass].try_emplace(Key);
			RefFrame& R = Inserted.first->second;
			if (Inserted.second) {
				R.Model = ModelLabel(Ref, Geometry->m_parent);
				PlaceReference(R, Ref);
			}
			UInt64 Values = MaterialValueKey(PropertyState);
			Mix Strict = Material, Loose = Surface;
			Strict.Add((UInt32)Values);
			Strict.Add((UInt32)(Values >> 32));
			Loose.Add((UInt32)Values);
			Loose.Add((UInt32)(Values >> 32));
			R.Draws++;
			InsertUnique<const void*>(R.Objects, Geometry);
			InsertUnique(R.Strict, Strict.H);
			auto Use = std::find_if(R.Surfaces.begin(), R.Surfaces.end(), [&](const SurfaceUse& U) { return U.Object == Geometry && U.Surface == Loose.H; });
			if (Use != R.Surfaces.end()) Use->Draws++;
			else R.Surfaces.push_back({ Geometry, Loose.H, 1 });
		}
		UInt64 LightSet = Info.Lighting ? LightSetKey(LightingProp) : 0;

		Mix MatLight;
		MatLight.Add((UInt32)Material.H);
		MatLight.Add((UInt32)(Material.H >> 32));
		MatLight.Add((UInt32)LightSet);
		MatLight.Add((UInt32)(LightSet >> 32));
		Mix Group = MatLight;
		Group.Add(Geometry->geomData);

		FrameSlot& S = gFrame[Pass][Class];
		S.Draws++;
		if (Info.Lighting) S.Lit++;
		S.Objects.insert(Geometry);
		if (Geometry->geomData) S.GeomData.insert(Geometry->geomData);
		S.Materials.insert(Material.H);
		S.LightSets.insert(LightSet);
		S.MatLights.insert(MatLight.H);
		S.Groups.insert(Group.H);
		if (Group.H != gLastGroup[Pass]) S.Runs++;
		gLastGroup[Pass] = Group.H;
		return Pass * Class_COUNT + Class;
	}

	void AddEngineTicks(int Slot, LONGLONG Ticks) {
		gFrame[Slot / Class_COUNT][Slot % Class_COUNT].EngineTicks += Ticks;
	}

	void FrameEnd() {
		gRootsValid = false;
		for (int c = 0; c < Class_COUNT; c++) {
			for (int b = 0; b < SizeBinCount; b++) {
				gWindowSizeBins[c][b] += gFrameSizeBins[c][b];
				gFrameSizeBins[c][b] = 0;
			}
		}
		for (int p = 0; p < Pass_COUNT; p++) {
			for (const auto& Entry : gRefFrame[p]) {
				const RefFrame& R = Entry.second;
				ModelRow& M = gModels[R.Model];
				M.Refs[p] += 1.0;
				M.Draws[p] += R.Draws;
				M.Objects[p] += (double)R.Objects.size();
				M.Strict[p] += (double)R.Strict.size();
				M.Loose[p] += R.LooseDraws();
				for (BandRow* Band : { &gRings[R.Ring < 0 ? RingCount - 1 : R.Ring], &gDistanceBins[R.DistanceBin] }) {
					Band->Refs[p] += 1.0;
					Band->Draws[p] += R.Draws;
					if (R.HasFar) Band->FarDraws[p] += R.Draws;
				}
			}
			gRefFrame[p].clear();
		}
		for (int p = 0; p < Pass_COUNT; p++) {
			gLastGroup[p] = 0;
			for (int c = 0; c < Class_COUNT; c++) {
				FrameSlot& S = gFrame[p][c];
				WindowRow& R = gWindow[p][c];
				R.Sum[Col_Draws] += S.Draws;
				R.Sum[Col_Objects] += (double)S.Objects.size();
				R.Sum[Col_GeomData] += (double)S.GeomData.size();
				R.Sum[Col_Materials] += (double)S.Materials.size();
				R.Sum[Col_LightSets] += (double)S.LightSets.size();
				R.Sum[Col_MatLights] += (double)S.MatLights.size();
				R.Sum[Col_Groups] += (double)S.Groups.size();
				R.Sum[Col_Runs] += S.Runs;
				R.Sum[Col_Lit] += S.Lit;
				R.EngineTicks += S.EngineTicks;
				if (S.Draws > R.MaxDraws) R.MaxDraws = S.Draws;
				S.Draws = S.Runs = S.Lit = 0;
				S.EngineTicks = 0;
				S.Objects.clear();
				S.GeomData.clear();
				S.Materials.clear();
				S.LightSets.clear();
				S.MatLights.clear();
				S.Groups.clear();
			}
		}
	}

	void Report(int Frames, LONGLONG QpcFreq) {
		double Recorded = 0.0;
		for (int p = 0; p < Pass_COUNT; p++)
			for (int c = 0; c < Class_COUNT; c++) Recorded += gWindow[p][c].Sum[Col_Draws];
		if (Recorded > 0.0 && Frames > 0 && QpcFreq > 0) {
			double Inv = 1.0 / Frames;
			double TicksToMs = 1000.0 / (double)QpcFreq;
			for (int p = 0; p < Pass_COUNT; p++) LogTable(p, Inv, TicksToMs);
			Logger::Log("[FrameProfile]   columns: geoData/mats/lights/mat+lt/groups are DISTINCT per frame; groups = (geometry data, material, light set),");
			Logger::Log("[FrameProfile]   the floor of instanced draws; runs = draws whose group differs from the previous draw of the pass; lit%% = draws with a light list.");
			LogSizeBins(Inv);
			LogModels(Inv);
			LogBands(Inv);
			if (!gOtherTops.empty()) {
				std::vector<std::pair<std::string, unsigned int>> Sorted(gOtherTops.begin(), gOtherTops.end());
				std::sort(Sorted.begin(), Sorted.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
				std::string Line;
				char Buffer[96];
				for (size_t i = 0; i < Sorted.size() && i < 8; i++) {
					_snprintf_s(Buffer, _TRUNCATE, "%s%.60s %.1f", i ? ", " : "", Sorted[i].first.c_str(), Sorted[i].second * Inv);
					Line += Buffer;
				}
				Logger::Log("[FrameProfile]   'other' draws by top node (per frame, all passes): %s", Line.c_str());
			}
		}
		for (int p = 0; p < Pass_COUNT; p++)
			for (int c = 0; c < Class_COUNT; c++) gWindow[p][c] = WindowRow();
		for (int c = 0; c < Class_COUNT; c++)
			for (int b = 0; b < SizeBinCount; b++) gWindowSizeBins[c][b] = 0.0;
		gOtherTops.clear();
		gModels.clear();
		for (BandRow& Band : gRings) Band = BandRow();
		for (BandRow& Band : gDistanceBins) Band = BandRow();
	}
}
