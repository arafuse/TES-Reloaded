#include <CommCtrl.h>
#include <intrin.h>
#include <algorithm>
#include <unordered_map>
#include <vector>
#include "RenderHook.h"
#include "WetActors.h"
#include "GrassTrail.h"
#include "OcclusionCulling.h"
#include "WaterReflectionPlane.h"
#include "LightMerge.h"
#include "BarkParallax.h"
#include "HavokStripProfile.h"

// --- Whole-frame plugin profiler (Develop.ProfileFrame) -----------------------
// Definitions for FrameProfiler.h; see that header for the bucket model and for
// why both clocks are measured. This TU is always compiled, so cross-file call
// sites only need the header (pulled in via Managers.h).
namespace FrameProfiler {

	bool         Active = false;
	bool         ShaderDetail = false;
	bool         DrawCensus = false;
	unsigned int Counters[Cnt_COUNT] = {};

	namespace {
		const char* const BucketNames[Buck_COUNT] = {
			"FrameTotal",
			"UpdateShaderStates", "SetSceneGraph", "UpdateConstants", "ShadowMaps",
			"Effects:BeforeTonemap", "Effects:AfterTonemap", "BeginScene", "ShaderHook",
			"Occ:Begin", "Occ:End", "Occ:Issue", "MidAlpha",
			"Hook:Engine", "Hook:SetCT", "Hook:Resolve", "Hook:MidScene", "Hook:ShellWater",
			"Mid:Resolve", "Mid:Setup", "Mid:Sun", "Mid:Probe", "Mid:ProbeRead", "Mid:Point", "Mid:Restore",
			"GrassTrail",
			"Pass:Far", "Pass:Shell", "Pass:Reflection",
			"Light:Process", "Light:Walk"
		};
		const char* const GpuBucketNames[Gpu_COUNT] = {
			"GPU:ShadowMaps", "GPU:ShadowExt", "GPU:ShadowPoint", "GPU:MainPass",
			"GPU:MidSun", "GPU:MidPoint", "GPU:MidAO", "GPU:Shell", "GPU:FirstPerson",
			"GPU:TreesNear", "GPU:TreesFar", "GPU:ActorOverlay", "GPU:TreesCopyNear", "GPU:TreesCopyFar"
		};
		const char* const GpuBucketNotes[Gpu_COUNT] = {
			"", "  (in ShadowMaps)", "  (in ShadowMaps)", "",
			"  (in MainPass unless no near water)", "  (in MainPass unless no near water)", "  (in MainPass)", "", "",
			"  (in ShadowExt)", "  (in ShadowExt)", "  (in ShadowExt)", "  (in TreesNear)", "  (in TreesFar)"
		};
		const char* const CounterNames[Cnt_COUNT] = {
			"Draws", "  reflection", "  far pass", "  shell", "  other", "SetCT", "SetPerGeomCT", "DepthResolves", "RenderedBlits", "Scenes",
			"GrassBatches", "GrassInstances", "GrassTris",
			"Grass <1k", "Grass 1-3k", "Grass 3-6k", "Grass 6-9k", "Grass >9k",
			"TreeItemsNear", "TreeItemsFar", "ActorItems",
			"TreeBranchesNear", "  groups", "TreeLeavesNear", "  groups",
			"TreeBranchesFar", "  groups", "TreeLeavesFar", "  groups",
			"TreeInstDraws", "TreeInstPieces",
			"OccCandidates", "OccQueried", "OccHidden", "OccCulled", "OccActors", "  hidden", "  culled",
			"LightPasses", "LightWalks", "Lights", "  dynamic", "  visible", "  geom pairs",
			"MergeClusters", "MergeMembers", "MergeHidden"
		};
		const int ReportFrames = 600;

		double       gFrameMs[Buck_COUNT] = {};   // this frame only; reset by FrameBegin
		double       gAccumMs[Buck_COUNT] = {};   // summed over the report window
		double       gMaxMs[Buck_COUNT]   = {};   // worst single frame in the window
		unsigned int gCalls[Buck_COUNT]   = {};
		unsigned int gAccumCounters[Cnt_COUNT] = {};
		unsigned int gMaxCounters[Cnt_COUNT]   = {};
		LONGLONG     gQpcFreq = 0;
		int          gFrames  = 0;

		// --- GPU timing (D3D9 timestamp queries), double-buffered --------------
		// Read one frame late so GetData never stalls the CPU, the same shape as
		// the effect-chain profiler. A device reset invalidates these queries and
		// timing then simply stops yielding samples until the game is restarted -
		// acceptable for a dev-only knob, and the report says so explicitly rather
		// than printing a wrong number.
		// One per-shader segment of the main pass: the draws from one pixel shader change to the next.
		struct ShaderSeg {
			const void*  Key;
			const char*  PixelName;
			const char*  VertexName;
			unsigned int Flags;
			unsigned int Draws;
		};
		const int MaxShaderSegs = 1024; // main-pass shader changes per frame; ~826 draws a frame in total

		struct GpuSlot {
			IDirect3DQuery9* Disjoint = NULL;
			IDirect3DQuery9* Freq     = NULL;
			IDirect3DQuery9* Begin    = NULL;
			IDirect3DQuery9* End      = NULL;
			IDirect3DQuery9* RangeBegin[Gpu_COUNT] = {};
			IDirect3DQuery9* RangeEnd[Gpu_COUNT]   = {};
			bool             RangeIssued[Gpu_COUNT] = {}; // both ends issued in the slot's frame
			IDirect3DQuery9* SegTs[MaxShaderSegs + 1] = {}; // segment i spans SegTs[i]..SegTs[i + 1]
			ShaderSeg        Segs[MaxShaderSegs] = {};
			int              SegCount  = 0;
			bool             SegClosed = false;               // the closing timestamp was issued
			bool             Pending  = false;
		};
		GpuSlot      gSlot[2];
		int          gActiveSlot     = -1;
		bool         gGpuAvailable   = false;
		bool         gGpuTried       = false;
		double       gGpuMs          = 0.0;
		double       gGpuMaxMs       = 0.0;
		unsigned int gGpuSamples     = 0;
		unsigned int gGpuRejNotReady = 0;
		unsigned int gGpuRejDisjoint = 0;
		const void*  gGrassTailKey  = NULL;
		const char*  gGrassTailName = NULL;
		int          gRangeState[Gpu_COUNT] = {};        // this frame: 0 idle, 1 begun, 2 ended
		double       gRangeMs[Gpu_COUNT] = {};
		double       gRangeMaxMs[Gpu_COUNT] = {};
		unsigned int gRangeSamples[Gpu_COUNT] = {};

		// Per-shader aggregates over the report window, keyed by pixel shader (NULL = mid-scene apply).
		struct ShaderAgg {
			const char*        PixelName  = "-";
			const char*        VertexName = "-";
			unsigned int       Flags = 0;
			double             Ms    = 0.0;
			unsigned long long Draws = 0;
			unsigned long long Segs  = 0;
		};
		std::unordered_map<const void*, ShaderAgg> gShaderAggs;
		unsigned int gSegFrames    = 0;
		unsigned int gSegOverflow  = 0;
		bool         gSegTried     = false;
		bool         gSegAvailable = false;

		void GpuEnsureSegQueries(IDirect3DDevice9* Device) {
			if (gSegTried) return;
			gSegTried = true;
			bool ok = true;
			for (int i = 0; i < 2 && ok; i++)
				for (int q = 0; q <= MaxShaderSegs && ok; q++)
					ok = Device->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &gSlot[i].SegTs[q]) == D3D_OK;
			gSegAvailable = ok;
			if (!ok) Logger::Log("[FrameProfile] per-shader GPU timestamps unavailable (CreateQuery failed); ProfileFrame = 2 reports as 1.");
		}

		const int CategoryCount = 6;
		const char* const CategoryNames[CategoryCount] = { "shadow apply", "near water", "grass", "tree", "actor", "other" };

		int ShaderCategory(unsigned int Flags) {
			if (Flags & Seg_MidScene)  return 0;
			if (Flags & Seg_NearWater) return 1;
			if (Flags & Seg_Grass)     return 2;
			if (Flags & Seg_Tree)      return 3;
			if (Flags & Seg_Actor)     return 4;
			return 5;
		}

		void ReportShaders() {
			if (!gSegFrames) return;
			double inv = 1.0 / gSegFrames;
			double mainMs = gRangeSamples[Gpu_MainPass] ? gRangeMs[Gpu_MainPass] / gRangeSamples[Gpu_MainPass] : 0.0;
			double pctInv = mainMs > 0.0 ? 100.0 / mainMs : 0.0;

			std::vector<const ShaderAgg*> sorted;
			double sum = 0.0;
			for (const auto& kv : gShaderAggs) { sorted.push_back(&kv.second); sum += kv.second.Ms; }
			std::sort(sorted.begin(), sorted.end(), [](const ShaderAgg* a, const ShaderAgg* b) { return a->Ms > b->Ms; });

			Logger::Log("[FrameProfile]   -- GPU:MainPass by pixel shader (%u frames; segments sum %.4f ms of MainPass %.4f; overflowed draws %u) --",
				gSegFrames, sum * inv, mainMs, gSegOverflow);
			Logger::Log("[FrameProfile]   %-14s %-14s %8s %6s %8s %7s  %-12s %s", "pixel", "vertex(first)", "ms", "%main", "draws", "changes", "category", "override");
			double catMs[CategoryCount] = {};
			double catDraws[CategoryCount] = {};
			size_t shown = 0;
			double restMs = 0.0;
			for (const ShaderAgg* a : sorted) {
				int cat = ShaderCategory(a->Flags);
				catMs[cat] += a->Ms;
				catDraws[cat] += (double)a->Draws;
				if (shown >= 40) { restMs += a->Ms; continue; }
				shown++;
				const char* ovr = (a->Flags & Seg_MidScene) ? "" : (a->Flags & Seg_OurPS) ? ((a->Flags & Seg_OurVS) ? "PS+VS" : "PS") : ((a->Flags & Seg_OurVS) ? "VS" : "vanilla");
				Logger::Log("[FrameProfile]   %-14s %-14s %8.4f %6.2f %8.1f %7.1f  %-12s %s", a->PixelName, a->VertexName,
					a->Ms * inv, a->Ms * inv * pctInv, a->Draws * inv, a->Segs * inv, CategoryNames[cat], ovr);
			}
			if (restMs > 0.0) Logger::Log("[FrameProfile]   (%u more shaders) %8.4f ms", (unsigned int)(sorted.size() - shown), restMs * inv);
			Logger::Log("[FrameProfile]   -- GPU:MainPass by category --");
			for (int c = 0; c < CategoryCount; c++)
				Logger::Log("[FrameProfile]   %-14s %8.4f ms %6.2f %%  %8.1f draws", CategoryNames[c], catMs[c] * inv, catMs[c] * inv * pctInv, catDraws[c] * inv);
		}

		void GpuEnsureQueries(IDirect3DDevice9* Device) {
			if (gGpuTried) return;
			gGpuTried = true;
			bool ok = true;
			for (int i = 0; i < 2 && ok; i++) {
				GpuSlot& s = gSlot[i];
				ok = ok && Device->CreateQuery(D3DQUERYTYPE_TIMESTAMPDISJOINT, &s.Disjoint) == D3D_OK;
				ok = ok && Device->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ,     &s.Freq)     == D3D_OK;
				ok = ok && Device->CreateQuery(D3DQUERYTYPE_TIMESTAMP,         &s.Begin)    == D3D_OK;
				ok = ok && Device->CreateQuery(D3DQUERYTYPE_TIMESTAMP,         &s.End)      == D3D_OK;
				for (int b = 0; b < Gpu_COUNT && ok; b++) {
					ok = ok && Device->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &s.RangeBegin[b]) == D3D_OK;
					ok = ok && Device->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &s.RangeEnd[b])   == D3D_OK;
				}
			}
			gGpuAvailable = ok;
			Logger::Log(ok ? "[FrameProfile] GPU timestamp queries created OK."
			               : "[FrameProfile] GPU timestamp queries unavailable (CreateQuery failed); reporting CPU only.");
		}

		// A slot that is not ready stays Pending and is retried next frame - it is
		// NEVER re-issued while pending, which would corrupt it so it never signals.
		void GpuTryCollect(GpuSlot& s) {
			if (!s.Pending) return;
			BOOL   disjoint = FALSE;
			UINT64 freq = 0, t0 = 0, t1 = 0;
			if (s.Disjoint->GetData(&disjoint, sizeof(disjoint), D3DGETDATA_FLUSH) != S_OK) { gGpuRejNotReady++; return; }
			if (s.Freq->GetData(&freq, sizeof(freq), 0) != S_OK) { gGpuRejNotReady++; return; }
			if (s.Begin->GetData(&t0, sizeof(t0), 0)    != S_OK) { gGpuRejNotReady++; return; }
			if (s.End->GetData(&t1, sizeof(t1), 0)      != S_OK) { gGpuRejNotReady++; return; }
			UINT64 r0[Gpu_COUNT] = {}, r1[Gpu_COUNT] = {};
			for (int b = 0; b < Gpu_COUNT; b++) {
				if (!s.RangeIssued[b]) continue;
				if (s.RangeBegin[b]->GetData(&r0[b], sizeof(UINT64), 0) != S_OK ||
				    s.RangeEnd[b]->GetData(&r1[b], sizeof(UINT64), 0)   != S_OK) { gGpuRejNotReady++; return; }
			}
			static UINT64 segTs[MaxShaderSegs + 1];
			int segCount = s.SegClosed ? s.SegCount : 0;
			for (int q = 0; segCount > 0 && q <= segCount; q++)
				if (s.SegTs[q]->GetData(&segTs[q], sizeof(UINT64), 0) != S_OK) { gGpuRejNotReady++; return; }
			s.Pending = false;
			if (disjoint || freq == 0 || t1 < t0) { gGpuRejDisjoint++; return; }
			double ms = (double)(t1 - t0) * 1000.0 / (double)freq;
			gGpuMs += ms;
			if (ms > gGpuMaxMs) gGpuMaxMs = ms;
			gGpuSamples++;
			for (int b = 0; b < Gpu_COUNT; b++) {
				if (!s.RangeIssued[b] || r1[b] < r0[b]) continue;
				double rms = (double)(r1[b] - r0[b]) * 1000.0 / (double)freq;
				gRangeMs[b] += rms;
				if (rms > gRangeMaxMs[b]) gRangeMaxMs[b] = rms;
				gRangeSamples[b]++;
			}
			if (segCount > 0) {
				gSegFrames++;
				for (int i = 0; i < segCount; i++) {
					const ShaderSeg& g = s.Segs[i];
					ShaderAgg& a = gShaderAggs[g.Key];
					a.PixelName = g.PixelName ? g.PixelName : "-";
					if (!a.Segs) a.VertexName = g.VertexName ? g.VertexName : "-";
					a.Flags |= g.Flags;
					if (segTs[i + 1] >= segTs[i]) a.Ms += (double)(segTs[i + 1] - segTs[i]) * 1000.0 / (double)freq;
					a.Draws += g.Draws;
					a.Segs++;
				}
			}
		}

		/// Mean cost of one QueryPerformanceCounter call, measured once.
		double QpcCostUs() {
			static double Cost = -1.0;
			if (Cost >= 0.0) return Cost;
			const int Calls = 20000;
			LONGLONG Start = QpcNow();
			for (int i = 0; i < Calls; i++) QpcNow();
			Cost = (double)(QpcNow() - Start) * 1e6 / (double)gQpcFreq / Calls;
			return Cost;
		}

		void Report() {
			double inv    = 1.0 / gFrames;
			double total  = gAccumMs[Buck_FrameTotal] * inv;
			double pctInv = total > 0.0 ? 100.0 / total : 0.0;

			Logger::Log("[FrameProfile] avg over %d frames (ms/frame; max = worst single frame):", gFrames);
			Logger::Log("[FrameProfile]   %-21s %8.4f ms  (max %8.4f)   CPU submission envelope", "FrameTotal", total, gMaxMs[Buck_FrameTotal]);
			if (gGpuSamples)
				Logger::Log("[FrameProfile]   %-21s %8.4f ms  (max %8.4f)   %u samples", "FrameTotal GPU", gGpuMs / gGpuSamples, gGpuMaxMs, gGpuSamples);
			else
				Logger::Log("[FrameProfile]   %-21s (no samples: available=%d notReady=%u disjoint=%u)", "FrameTotal GPU", (int)gGpuAvailable, gGpuRejNotReady, gGpuRejDisjoint);

			double sum = 0.0;
			Logger::Log("[FrameProfile]   -- plugin buckets (disjoint; subtracted from the envelope) --");
			for (int i = TopLevelBegin; i < TopLevelEnd; i++) {
				double ms = gAccumMs[i] * inv;
				sum += ms;
				Logger::Log("[FrameProfile]   %-21s %8.4f ms  (max %8.4f) %6.2f %%  %9.1f calls/frame",
					BucketNames[i], ms, gMaxMs[i], ms * pctInv, gCalls[i] * inv);
			}
			// A negative residual means two top-level buckets overlapped, i.e. the
			// disjointness assumption is wrong - not that the game render is free.
			Logger::Log("[FrameProfile]   %-21s %8.4f ms                       %6.2f %%  (game render + unhooked plugin work)",
				"Other", total - sum, (total - sum) * pctInv);

			Logger::Log("[FrameProfile]   -- ShaderHook detail (NESTED; not part of the sum above) --");
			for (int i = TopLevelEnd; i < Buck_COUNT; i++) {
				if (i == Buck_MidResolve) Logger::Log("[FrameProfile]   -- Hook:MidScene detail (NESTED; Mid:ProbeRead is inside Mid:Probe) --");
				if (i == Buck_PassFar) Logger::Log("[FrameProfile]   -- pass spans (whole-pass CPU, cull + draws; overlap the buckets above) --");
				double ms = gAccumMs[i] * inv;
				Logger::Log("[FrameProfile]   %-21s %8.4f ms  (max %8.4f) %6.2f %%  %9.1f calls/frame",
					BucketNames[i], ms, gMaxMs[i], ms * pctInv, gCalls[i] * inv);
			}

			if (gGpuSamples) {
				Logger::Log("[FrameProfile]   -- GPU ranges (ms on frames that ran them; nested ranges noted) --");
				for (int b = 0; b < Gpu_COUNT; b++) {
					if (gRangeSamples[b])
						Logger::Log("[FrameProfile]   %-21s %8.4f ms  (max %8.4f)   %u samples%s", GpuBucketNames[b],
							gRangeMs[b] / gRangeSamples[b], gRangeMaxMs[b], gRangeSamples[b], GpuBucketNotes[b]);
					else
						Logger::Log("[FrameProfile]   %-21s (not run)", GpuBucketNames[b]);
				}
				ReportShaders();
			}

			// Every CPU scope costs two QueryPerformanceCounter calls, charged to its enclosing buckets.
			double scopes = 0.0;
			for (int i = TopLevelBegin; i < Buck_COUNT; i++) scopes += gCalls[i] * inv;
			double qpcUs = QpcCostUs();
			Logger::Log("[FrameProfile]   profiler self-cost: %.1f scopes/frame x 2 QPC x %.4f us = %.4f ms/frame (census %s; its QPC pair per draw is extra)",
				scopes, qpcUs, scopes * 2.0 * qpcUs / 1000.0, DrawCensus ? "ON" : "off");
			Logger::Log("[FrameProfile]   -- counters (per frame) --");
			for (int i = 0; i < Cnt_COUNT; i++)
				Logger::Log("[FrameProfile]   %-21s %9.1f  (max %u)", CounterNames[i], gAccumCounters[i] * inv, gMaxCounters[i]);
		}

		// Each report window stands alone, so two builds can be compared by reading
		// one window from each rather than by differencing running totals.
		void ResetWindow() {
			for (int i = 0; i < Buck_COUNT; i++) { gAccumMs[i] = 0.0; gMaxMs[i] = 0.0; gCalls[i] = 0; }
			for (int i = 0; i < Cnt_COUNT; i++)  { gAccumCounters[i] = 0; gMaxCounters[i] = 0; }
			gGpuMs = 0.0; gGpuMaxMs = 0.0; gGpuSamples = 0;
			gGpuRejNotReady = 0; gGpuRejDisjoint = 0;
			for (int b = 0; b < Gpu_COUNT; b++) { gRangeMs[b] = 0.0; gRangeMaxMs[b] = 0.0; gRangeSamples[b] = 0; }
			gShaderAggs.clear();
			gSegFrames = 0; gSegOverflow = 0;
			gFrames = 0;
		}
	}

	void Accumulate(int bucket, LONGLONG start) {
		gFrameMs[bucket] += (double)(QpcNow() - start) * 1000.0 / (double)gQpcFreq;
		gCalls[bucket]++;
	}

	void GpuBegin(int bucket) {
		if (!Active || gActiveSlot < 0 || gRangeState[bucket] != 0) return;
		gSlot[gActiveSlot].RangeBegin[bucket]->Issue(D3DISSUE_END);
		gRangeState[bucket] = 1;
	}

	void GpuEnd(int bucket) {
		if (gActiveSlot < 0 || gRangeState[bucket] != 1) return;
		GpuSlot& s = gSlot[gActiveSlot];
		if (bucket == Gpu_MainPass && s.SegCount > 0) {
			s.SegTs[s.SegCount]->Issue(D3DISSUE_END);
			s.SegClosed = true;
		}
		s.RangeEnd[bucket]->Issue(D3DISSUE_END);
		gRangeState[bucket] = 2;
	}

	void SetGrassTailKey(const void* Key, const char* Name) {
		gGrassTailKey = Key;
		gGrassTailName = Name;
	}

	void GpuShaderSegment(const void* Key, const char* PixelName, const char* VertexName, unsigned int Flags) {
		if (!ShaderDetail || !Active || gActiveSlot < 0 || gRangeState[Gpu_MainPass] != 1) return;
		GpuSlot& s = gSlot[gActiveSlot];
		if (s.SegCount > 0) {
			ShaderSeg& Last = s.Segs[s.SegCount - 1];
			if (Last.Key == Key && Last.Flags == Flags && !(Flags & Seg_GrassBatch)) { Last.Draws++; return; }
			if (s.SegCount == MaxShaderSegs) { Last.Draws++; gSegOverflow++; return; }
			if ((Last.Flags & Seg_GrassBatch) && !(Flags & Seg_Grass) && gGrassTailKey) {
				Last.Key = gGrassTailKey;
				Last.PixelName = gGrassTailName;
			}
		}
		s.SegTs[s.SegCount]->Issue(D3DISSUE_END);
		s.Segs[s.SegCount++] = { Key, PixelName, VertexName, Flags, (Flags & Seg_MidScene) ? 0u : 1u };
	}

	void FrameBegin() {
		Active = TheSettingManager && TheSettingManager->SettingsMain.Develop.ProfileFrame != 0;
		HavokStripProfile::SetEnabled(Active);
		for (int b = 0; b < Gpu_COUNT; b++) gRangeState[b] = 0;
		if (!Active) return;
		if (gQpcFreq == 0) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); gQpcFreq = f.QuadPart; }
		for (int i = 0; i < Buck_COUNT; i++) gFrameMs[i] = 0.0;
		for (int i = 0; i < Cnt_COUNT; i++)  Counters[i] = 0;

		gActiveSlot = -1;
		IDirect3DDevice9* Device = TheRenderManager ? TheRenderManager->device : NULL;
		if (!Device) return;
		GpuEnsureQueries(Device);
		if (!gGpuAvailable) return;
		// Only start a measurement on a slot whose previous result has been
		// collected; if both are still pending, skip GPU timing this frame.
		for (int i = 0; i < 2; i++) if (!gSlot[i].Pending) { gActiveSlot = i; break; }
		if (gActiveSlot >= 0) {
			GpuSlot& s = gSlot[gActiveSlot];
			s.Disjoint->Issue(D3DISSUE_BEGIN);
			s.Begin->Issue(D3DISSUE_END);
			s.SegCount = 0;
			s.SegClosed = false;
		}
		ShaderDetail = false;
		DrawCensus = TheSettingManager->SettingsMain.Develop.ProfileDrawCensus != 0;
		if (TheSettingManager->SettingsMain.Develop.ProfileFrame >= 2 && gActiveSlot >= 0) {
			GpuEnsureSegQueries(Device);
			ShaderDetail = gSegAvailable;
		}
	}

	void FrameEnd() {
		if (!Active) return;
		Active = false; // disarm first: nothing below should record into this frame

		if (gGpuAvailable) {
			if (gActiveSlot >= 0) {
				GpuSlot& s = gSlot[gActiveSlot];
				s.End->Issue(D3DISSUE_END);
				s.Freq->Issue(D3DISSUE_END);
				s.Disjoint->Issue(D3DISSUE_END);
				for (int b = 0; b < Gpu_COUNT; b++) s.RangeIssued[b] = gRangeState[b] == 2;
				s.Pending = true;
			}
			// Collect any slot pending from a previous frame (not the one just issued).
			for (int i = 0; i < 2; i++) if (i != gActiveSlot) GpuTryCollect(gSlot[i]);
			gActiveSlot = -1;
		}

		for (int i = 0; i < Buck_COUNT; i++) {
			gAccumMs[i] += gFrameMs[i];
			if (gFrameMs[i] > gMaxMs[i]) gMaxMs[i] = gFrameMs[i];
		}
		for (int i = 0; i < Cnt_COUNT; i++) {
			gAccumCounters[i] += Counters[i];
			if (Counters[i] > gMaxCounters[i]) gMaxCounters[i] = Counters[i];
		}
		DrawStats::FrameEnd();
		if (++gFrames < ReportFrames) return;
		Report();
		DrawStats::Report(gFrames, gQpcFreq);
		HavokStripProfile::Report(gFrames);
		ResetWindow();
	}
}


#if defined(NEWVEGAS)
#define kRender 0x008706B0
#define kProcessImageSpaceShaders 0x00B55AC0
#define kBeginScene 0x00E74F40
#define kMenuRenderedTexture 0x011DED3C
#define kShowDetectorWindow 0x004D61B0
#define kDetectorWindowScale 0x004D67A5
#define kDetectorWindowScaleReturn 0x004D67E9
static const UInt32 kRenderInterface = 0x007144D3;
static const UInt32 kRenderInterfaceReturn = 0x007144D8;
static const UInt32 kRenderInterfaceMethod = 0x007134D0;
static const UInt32 kSetTileShaderConstants = 0x00BCAAD7;
static const UInt32 kSetTileShaderConstantsReturn = 0x00BCAADE;
static const UInt32 kMultiBoundWaterHeightFix1 = 0x006FAE04;
static const UInt32 kMultiBoundWaterHeightFix2 = 0x006FAF50;
static const UInt32 kDetectorWindowSetNodeName = 0x004D678A;
static const UInt32 kDetectorWindowCreateTreeView = 0x004D6476;
static const UInt32 kDetectorWindowCreateTreeViewReturn = 0x004D647F;
static const UInt32 kDetectorWindowDumpAttributes = 0x004D6A2E;
static const UInt32 kDetectorWindowDumpAttributesReturn = 0x004D69C5;
#elif defined(OBLIVION)
#define kRender 0x0040C830
#define kProcessImageSpaceShaders 0x007B48E0
#define kBeginScene 0x0076BE00
#define kMenuRenderedTexture 0x00B333E8
#define kShowDetectorWindow 0x00496CB0
#define kDetectorWindowScale 0x004965A8
#define kDetectorWindowScaleReturn 0x0049660F
static const UInt32 kRenderInterface = 0x0057F3F3;
static const UInt32 kRenderInterfaceReturn = 0x0057F3F8;
static const UInt32 kRenderInterfaceMethod = 0x0070E0A0;
static const UInt32 kDetectorWindowSetNodeName = 0x0049658E;
static const UInt32 kDetectorWindowCreateTreeView = 0x00495E1F;
static const UInt32 kDetectorWindowCreateTreeViewReturn = 0x00495E27;
static const UInt32 kDetectorWindowDumpAttributes = 0x004967C7;
static const UInt32 kDetectorWindowDumpAttributesReturn = 0x004967CD;
// Engine global set to 1 around the water-reflection WorldSceneGraph render (0x004D0404/0x004D0413)
// and read by the game's shader setup to alter behavior during that pass.
static UInt8* const kIsRenderingWaterReflections = (UInt8*)0x00B42E86;
/// Set by NiRenderer_ReflectionPass (0x49BEF0) from 0x49C4CC to 0x49C809, around the reflection map's
/// scene walk and draws. 0xB42E86 is not set on that path.
static UInt8* const kIsRenderingReflectionPass = (UInt8*)0x00B42CE8;
#elif defined(SKYRIM)
#define kRender 0x0069BDF0
#define kProcessImageSpaceShaders 0x00C70DA0
#define kBeginScene 0x00CDA620
#define kMenuRenderedTexture 0x01B2E8D8
static const UInt32 kRenderInterface = 0x00A5CB57;
static const UInt32 kRenderInterfaceReturn = 0x00A5CB5C;
static const UInt32 kRenderInterfaceMethod = 0x00A623F0;
static const UInt32 kRenderFirstPersonNode = 0x0069BD27;
static const UInt32 kRenderFirstPersonNodeRepeat = 0x0069BCC4;
static const UInt32 kRenderFirstPersonNodeReturn = 0x0069BD32;
static const UInt32 kClearDepth = 0x00698BBA;
static const UInt32 kClearDepthReturn = 0x00698BC3;
static const UInt32 kSetShadowDistance = 0x00CBB140;
static const UInt32 kSetShadowDistanceReturn = 0x00CBB146;
static const UInt32 kSetShadowDistanceShader = 0x00CB7365;
static const UInt32 kSetShadowDistanceShaderReturn = 0x00CB736D;
static const UInt32 kFixSunFlags = 0x0069A92F;
static const UInt32 kFixSunFlagsReturn = 0x0069A938;
static UInt32 ClearMode = 0;
#endif

// --- Savegame screenshot -----------------------------------------------------------------------
// The engine takes a save's thumbnail by re-entering kRender (0x0040C830) - the SAME function the
// visible frame goes through - a second time in the saving frame, with the thumbnail texture as the
// render-to-texture argument that arrives at TrackProcessImageSpaceShaders as RenderedTexture2.
// That render is NOT a private one: it rasterises the scene into the engine's shared
// full-resolution HDR scene buffer (measured: 3840x2160 A16B16G16R16F, the same surface every
// normal frame renders into), through a viewport the engine narrows to the top 9/16 of the target
// so the thumbnail comes out 16:9. The frame's display path then consumes that buffer, so its
// post-screenshot contents get presented for one frame: the scene squeezed into the top half of the
// screen with OR's post chain deliberately skipped - the "flash of sky" on every quicksave.
//
// SceneHdrSurface is latched from a NORMAL frame, where RenderedTexture1's buffer is that shared
// surface; the screenshot render is bracketed with a snapshot/restore of it so the visible frame
// keeps the image it already had. SceneHdrBackup is created on the first save and kept, and is
// rebuilt if the buffer's description ever changes (resolution change / device reset).
static IDirect3DSurface9*	SceneHdrSurface		= NULL;
static IDirect3DSurface9*	SceneHdrBackup		= NULL;
static D3DSURFACE_DESC		SceneHdrBackupDesc	= {};

class RenderHook {
public:
	void*	TrackShowDetectorWindow(HWND, HINSTANCE, NiNode*, char*, int, int, int, int);
	bool	TrackBeginScene();
#if defined(NEWVEGAS)
	void	TrackRender(BSRenderedTexture* RenderedTexture, int Arg2, int Arg3);
	void	TrackRenderWorldSceneGraph(Sun* SkySun, UInt8 IsFirstPerson, UInt8 WireFrame, UInt8 Arg4);
	void	TrackRenderFirstPerson(NiDX9Renderer* Renderer, NiGeometry* Geo, Sun* SkySun, BSRenderedTexture* RenderedTexture);
	float	TrackGetWaterHeightLOD();
#elif defined (OBLIVION)
	void	TrackRender(BSRenderedTexture*);
	bool	TrackEndTargetGroup(NiCamera*, NiRenderTargetGroup*);
	void	TrackHDRRender(NiScreenElements*, BSRenderedTexture**, BSRenderedTexture**, UInt8);
	UInt32	TrackSetupShaderPrograms(NiGeometry*, NiSkinInstance*, NiSkinPartition::Partition*, NiGeometryBufferData*, NiPropertyState*, NiDynamicEffectState*, NiTransform*, UInt32);
	void	TrackCullingBSFadeNode(NiCullingProcess*);
	void	TrackWaterReflectionCull(NiAVObject*);
	UInt32	TrackReflectionPass(UInt32, UInt32);
	float	TrackFarPlane();
	HRESULT TrackSetSamplerState(UInt32, D3DSAMPLERSTATETYPE, UInt32, UInt8);
#elif defined(SKYRIM)
	void	TrackRender(BSRenderedTexture* RenderedTexture, int Arg2, int Arg3);
	bool	TrackSetupRenderingPass(UInt32 Arg1, UInt32 Arg2);
	void	TrackRenderWorldSceneGraph(Sun* SkySun, UInt8 IsFirstPerson, UInt8 WireFrame);
#endif

};

void* (__thiscall RenderHook::* ShowDetectorWindow)(HWND, HINSTANCE, NiNode*, char*, int, int, int, int);
void* (__thiscall RenderHook::* TrackShowDetectorWindow)(HWND, HINSTANCE, NiNode*, char*, int, int, int, int);
void* RenderHook::TrackShowDetectorWindow(HWND Handle, HINSTANCE Instance, NiNode* RootNode, char* FormCaption, int X, int Y, int Width, int Height) {

	NiAVObject* Object = NULL;
	void* r = NULL;
	
	r = (this->*ShowDetectorWindow)(Handle, Instance, RootNode, "Pipeline detector by Alenet", X, Y, 1024, 1024);
	for (int i = 0; i < RootNode->m_children.end; i++) {
		NiNode* Node = (NiNode*)RootNode->m_children.data[i];
		Node->m_children.data[0] = NULL;
		Node->m_children.data[1] = NULL;
		Node->m_children.end = 0;
		Node->m_children.numObjs = 0;
	}
	return r;

}

bool (__thiscall RenderHook::* BeginScene)();
bool (__thiscall RenderHook::* TrackBeginScene)();
bool RenderHook::TrackBeginScene() {

	TheShaderManager->BeginScene();
	return (this->*BeginScene)();

}
#if defined(NEWVEGAS)
void (__thiscall RenderHook::* Render)(BSRenderedTexture*, int, int);
void (__thiscall RenderHook::* TrackRender)(BSRenderedTexture*, int, int);
void RenderHook::TrackRender(BSRenderedTexture* RenderedTexture, int Arg2, int Arg3) {
	
	TheRenderManager->SetSceneGraph();
	TheShaderManager->UpdateConstants();
	if (TheSettingManager->SettingsMain.Develop.TraceShaders && *RenderWindowNode == NULL && TheKeyboardManager->OnKeyDown(TheSettingManager->SettingsMain.Develop.TraceShaders) && MenuManager->IsActive(Menu::MenuType::kMenuType_None)) {
		*RenderWindowNode = (NiNode*)MemoryAlloc(sizeof(NiNode));
		NiNode* Node = *RenderWindowNode;
		Node->New(4096);
		Node->SetName("Passes...");
	}
	(this->*Render)(RenderedTexture, Arg2, Arg3);

}

void (__cdecl * SetupRenderingPass)(UInt32, NiD3DShader*) = (void (__cdecl *)(UInt32, NiD3DShader*))0x00B99390;
void __cdecl TrackSetupRenderingPass(UInt32 PassIndex, NiD3DShader* Shader) {
	
	SetupRenderingPass(PassIndex, Shader);

	NiGeometry* Geometry = *(NiGeometry**)(*(void**)0x011F91E0);
	NiD3DPass* Pass = *(NiD3DPass**)0x0126F74C;
	NiD3DVertexShaderEx* VertexShader = (NiD3DVertexShaderEx*)Pass->VertexShader;
	NiD3DPixelShaderEx* PixelShader = (NiD3DPixelShaderEx*)Pass->PixelShader;
	NiNode* RenderWindowRootNode = *RenderWindowNode;

	if (VertexShader && PixelShader) {
		if (VertexShader->ShaderProg) VertexShader->ShaderProg->SetCT();
		if (PixelShader->ShaderProg) PixelShader->ShaderProg->SetCT();
		if (RenderWindowRootNode) {
			char Name[256];
			NiNode* Node = (NiNode*)MemoryAlloc(sizeof(NiNode)); Node->New(2);
			sprintf(Name, "Pass %s (%s %s)", Geometry->m_pcName, VertexShader->ShaderName, PixelShader->ShaderName);
			if (!VertexShader->ShaderProg) strcat(Name, " - Vertex: vanilla");
			if (!PixelShader->ShaderProg) strcat(Name, " - Pixel: vanilla");
			Node->SetName(Name);
			Node->m_children.Add((NiAVObject**)&Geometry->m_parent); // We do not use the AddObject to avoid to alter the original object
			Node->m_children.Add((NiAVObject**)&Geometry); // Same as above
			RenderWindowRootNode->AddObject(Node, 1);
		}
	}

}

void (__thiscall RenderHook::* RenderWorldSceneGraph)(Sun*, UInt8, UInt8, UInt8);
void (__thiscall RenderHook::* TrackRenderWorldSceneGraph)(Sun*, UInt8, UInt8, UInt8);
void RenderHook::TrackRenderWorldSceneGraph(Sun* SkySun, UInt8 IsFirstPerson, UInt8 WireFrame, UInt8 Arg4) {
	
	(this->*RenderWorldSceneGraph)(SkySun, IsFirstPerson, WireFrame, Arg4);
	if (Player->IsThirdPersonView()) TheRenderManager->ResolveDepthBuffer();

}

void (__thiscall RenderHook::* RenderFirstPerson)(NiDX9Renderer*, NiGeometry*, Sun*, BSRenderedTexture*);
void (__thiscall RenderHook::* TrackRenderFirstPerson)(NiDX9Renderer*, NiGeometry*, Sun*, BSRenderedTexture*);
void RenderHook::TrackRenderFirstPerson(NiDX9Renderer* Renderer, NiGeometry* Geo, Sun* SkySun, BSRenderedTexture* RenderedTexture) {
	
	(this->*RenderFirstPerson)(Renderer, Geo, SkySun, RenderedTexture);
	TheRenderManager->ResolveDepthBuffer();
	TheRenderManager->Clear(NULL, NiRenderer::kClear_ZBUFFER);
	ThisCall(0x00874C10, Global);
	(this->*RenderFirstPerson)(Renderer, Geo, SkySun, RenderedTexture);

}

float (__thiscall RenderHook::* GetWaterHeightLOD)();
float (__thiscall RenderHook::* TrackGetWaterHeightLOD)();
float RenderHook::TrackGetWaterHeightLOD() {
	
	TESWorldSpace* Worldspace = (TESWorldSpace*)this;
	float r = Worldspace->waterHeight;

	// Due to compiler optimization, the function GetWaterHeightLOD is "shared" as general method that returns ECX + 0x07C
	if (*(void**)Worldspace == (void*)0x0103195C) r = Tes->GetWaterHeight(Player);
	return r;

}

void (__cdecl * SetShaderPackage)(int, int, UInt8, int, char*, int) = (void (__cdecl *)(int, int, UInt8, int, char*, int))0x00B4F710;
void __cdecl TrackSetShaderPackage(int Arg1, int Arg2, UInt8 Force1XShaders, int Arg4, char* GraphicsName, int Arg6) {

	SetShaderPackage(Arg1, Arg2, Force1XShaders, Arg4, GraphicsName, Arg6);

}

void RenderMainMenuMovie() {

	if (TheSettingManager->SettingsMain.Main.ReplaceIntro && MenuManager->IsActive(Menu::MenuType::kMenuType_Main))
		Binker::Render(TheRenderManager->device, TheSettingManager->CurrentPath, MainMenuMovie, TheRenderManager->width, TheRenderManager->height);
	else
		Binker::Close(TheRenderManager->device);

}

void SetTileShaderAlpha() {

	if (MenuManager->IsActive(Menu::MenuType::kMenuType_Main)) {
		NiVector4 TintColor = { 1.0f, 1.0f, 1.0f, 0.0f };
		float ViewProj[16];
		TheRenderManager->device->GetVertexShaderConstantF(0, ViewProj, 4);
		if ((int)ViewProj[3] == -1 && (int)ViewProj[7] == 1 && (int)ViewProj[15] == 1) TheRenderManager->device->SetPixelShaderConstantF(0, (const float*)&TintColor, 1);
	}

}

static __declspec(naked) void SetTileShaderConstants() {

	__asm {
		pushad
		call	SetTileShaderAlpha
		popad
		cmp		byte ptr [esi + 0xAC], 0
		jmp		kSetTileShaderConstantsReturn
	}

}

float MultiBoundWaterHeightFix() {

	return Player->pos.z;

}

#elif defined(OBLIVION)
void (__thiscall RenderHook::* Render)(BSRenderedTexture*);
void (__thiscall RenderHook::* TrackRender)(BSRenderedTexture*);
void RenderHook::TrackRender(BSRenderedTexture* RenderedTexture) {
	FrameProfiler::FrameBegin();
	FrameProfiler::Scope FrameScope(FrameProfiler::Buck_FrameTotal);
	TheFrameRateManager->UpdateFrameTime();
	LightMerge::ApplyFrame();

	// The sampler's phase boundary is the same envelope FrameProfiler measures,
	// so "render" means the same thing in both reports.
	SampleProfiler::CheckKey();
	SampleProfiler::InRender = true;

	TheShaderManager->UpdateShaderStates();
	TheRenderManager->SetSceneGraph();
	TheShaderManager->UpdateConstants();
	if (TheRenderManager->BackBuffer) TheRenderManager->defaultRTGroup->RenderTargets[0]->data->Surface = TheRenderManager->defaultRTGroup->RenderTargets[1]->data->Surface;
	if (TheSettingManager->SettingsMain.Develop.TraceShaders && *RenderWindowNode == NULL && TheKeyboardManager->OnKeyPressed(TheSettingManager->SettingsMain.Develop.TraceShaders)) {
		*RenderWindowNode = (NiNode*)MemoryAlloc(sizeof(NiNode));
		NiNode* Node = *RenderWindowNode;
		Node->New(4096);
		Node->SetName("Passes...");
	}
	if (TheSettingManager->SettingsMain.Develop.LogShaders && TheKeyboardManager->OnKeyPressed(TheSettingManager->SettingsMain.Develop.LogShaders)) Logger::Log("START FRAME LOG");
	(this->*Render)(RenderedTexture);
	LightMerge::RestoreFrame();

	// Close the envelope before FrameEnd, so the residual FrameEnd computes covers
	// everything the engine's nested Render() did and the report is not timed into
	// the frame it is reporting on.
	FrameScope.Close();
	FrameProfiler::FrameEnd();
	SampleProfiler::InRender = false;
}

bool (__thiscall RenderHook::* EndTargetGroup)(NiCamera*, NiRenderTargetGroup*);
bool (__thiscall RenderHook::* TrackEndTargetGroup)(NiCamera*, NiRenderTargetGroup*);
bool RenderHook::TrackEndTargetGroup(NiCamera* Camera, NiRenderTargetGroup* TargetGroup) {

	if (TheRenderManager->BackBuffer) TargetGroup = TheRenderManager->defaultRTGroup;
	return (this->*EndTargetGroup)(Camera, TargetGroup);

}

// The engine's own HDR image-space shader: eye adaptation, bloom and tone mapping of the
// floating-point scene down to SDR. Not the HDR10 output (Hdr10Output.cpp).
void (__thiscall RenderHook::* HDRRender)(NiScreenElements*, BSRenderedTexture**, BSRenderedTexture**, UInt8);
void (__thiscall RenderHook::* TrackHDRRender)(NiScreenElements*, BSRenderedTexture**, BSRenderedTexture**, UInt8);
void RenderHook::TrackHDRRender(NiScreenElements* ScreenElements, BSRenderedTexture** RenderedTexture1, BSRenderedTexture** RenderedTexture2, UInt8 Arg4) {
	
	//NOTE: textures are set here because applying surface changes directly to the RT interferes with the Refraction shader
	
	// Not for the savegame thumbnail: it skips OR's effect chain, so EffectTexture
	// still holds the previous frame; let the engine tonemap its own render.
	if (TheSettingManager->SettingsMain.Main.RenderEffectsBeforeTonemap && !TheRenderManager->IsSaveGameScreenShot) {
		BSRenderedTexture* rt1 = *RenderedTexture1;
		rt1->RenderedTexture->rendererData->dTexture = TheShaderManager->EffectTexture;
		(this->*HDRRender)(ScreenElements, RenderedTexture1, RenderedTexture2, Arg4);
		//Copy back to SourceBuffer for vanilla image space effects that needed fixes
		TheRenderManager->device->StretchRect(TheRenderManager->currentRTGroup->RenderTargets[0]->data->Surface, NULL, TheShaderManager->SourceSurface, NULL, D3DTEXF_NONE);
	}
	else {
		(this->*HDRRender)(ScreenElements, RenderedTexture1, RenderedTexture2, Arg4);
	}

}

#if defined(OBLIVION)
// Vtables used to recognise the scene-graph node types the reflection cull may drop. Own copies:
// ShadowManager.cpp's set is file-static, and only the three container node types matter here.
static const void* VFTNiNodeRefl			= (void*)0x00A7E38C;
static const void* VFTBSFadeNodeRefl		= (void*)0x00A3F944;
static const void* VFTBSFaceGenNiNodeRefl	= (void*)0x00A64F5C;

// TESWaterCullingProcess_ReflectionCull (0x0049CBF0), the per-object entry point of the culling
// process that fills the water reflection map. The reflection pass re-renders the scene into a
// separate target after the main pass (see memory water-reflection-pass-detection), so anything
// dropped here is a draw saved outright.
//
// Two rejections, both cheap and both conservative:
//   * the bound is too small on screen to survive the reflection map's downscale, and
//   * the whole bound sits below the water plane, so it cannot appear in a reflection of it.
// Only container nodes are tested; geometry and anything else is passed straight through, which
// keeps the cull at the subtree granularity the engine already walks.
//
// The size test is taken against the main scene camera, not the mirrored reflection camera. That
// is deliberate and approximate: the two see the same world at nearly the same distance, so an
// object too small to matter in the player's view is too small in the reflection as well, and the
// scene camera is the one already published here.
//
// Off unless Main.WaterReflectionCullMinSize is set: the threshold is a share of screen area
// (see GetScreenSpaceBoundSize for the scale) and the useful value depends on reflection map size
// and view distance, so it wants tuning in game rather than a guessed default.
void (__thiscall RenderHook::* WaterReflectionCull)(NiAVObject*);
void (__thiscall RenderHook::* TrackWaterReflectionCull)(NiAVObject*);
void RenderHook::TrackWaterReflectionCull(NiAVObject* Object) {

	float MinScreenPercent = TheSettingManager->SettingsMain.Main.WaterReflectionCullMinSize;

	if (MinScreenPercent > 0.0f && Object && WorldSceneGraph) {
		const void* VFT = *(const void**)Object;
		if (VFT == VFTNiNodeRefl || VFT == VFTBSFadeNodeRefl || VFT == VFTBSFaceGenNiNodeRefl) {
			NiCamera* Camera = WorldSceneGraph->camera;
			NiBound* Bound = Object->GetWorldBound();
			if (Camera && Bound && Bound->Radius > 0.0f) {
				// Bound top, not the node pivot: the pivot can sit arbitrarily far from the mesh.
				if (Bound->Center.z + Bound->Radius < WaterReflectionPlane::ReflectionPlaneHeight(TheShaderManager->ShaderConst.Water.waterSettings.x)) return;

				NiPoint2 BoundSize = { 0.0f, 0.0f };
				TheRenderManager->GetScreenSpaceBoundSize(&BoundSize, Bound, Camera);
				if (BoundSize.x * BoundSize.y * 100.0f < MinScreenPercent) return;
			}
		}
	}
	(this->*WaterReflectionCull)(Object);

}

/// Replaces the reflection pass's call to GridDistantArray's loaded-cell visibility function
/// (0x00483CD0, called at 0x0049C75A with Hide = 0), which shows the distant statics of every loaded
/// cell. The pass hides the real objects of the outer ring only, so with bUseWaterReflectionsStatics
/// on, the inner cells drew both versions of each static in the same place and the reflection
/// flickered. Hides the distant statics again wherever the cell's real node is drawn; the engine's
/// own call after the pass hides them all.
static void __fastcall TrackShowDistantStatics(GridDistantArray* Distant, void* Edx, UInt32 Hide) {

	static const UInt8*  const UseWaterReflectionsStatics = (UInt8*)0x00B07078;
	static const UInt32* const SettingGridDistantCount = (UInt32*)0x00B06A90;

	ThisCall(0x00483CD0, Distant, Hide);
	if (Hide || !*UseWaterReflectionsStatics || !Tes->gridCellArray) return;

	for (UInt32 x = 0; x < *SettingGridsToLoad; x++) {
		for (UInt32 y = 0; y < *SettingGridsToLoad; y++) {
			TESObjectCELL* Cell = Tes->gridCellArray->GetCell(x, y);
			NiNode* CellNode = Cell ? Cell->niNode : NULL;
			if (!CellNode || (CellNode->m_flags & NiAVObject::kFlag_AppCulled)) continue;
			NiNode* DistantNode = Distant->grid[(x + *SettingGridDistantCount) * Distant->size + y + *SettingGridDistantCount].niNode;
			if (DistantNode) DistantNode->m_flags |= NiAVObject::kFlag_AppCulled;
		}
	}

}

// NiRenderer_ReflectionPass (0x0049BEF0, thiscall, two dword arguments, ret 8), called once a frame
// from 0x0049E9BF. Hooked to time the whole reflection pass for the frame profiler and, for
// WaterReflectionPlane, to apply the picked plane height before the pass and record the one it used.
UInt32 (__thiscall RenderHook::* ReflectionPass)(UInt32, UInt32);
UInt32 (__thiscall RenderHook::* TrackReflectionPass)(UInt32, UInt32);
UInt32 RenderHook::TrackReflectionPass(UInt32 Arg1, UInt32 Arg2) {

	WaterReflectionPlane::EndQuery();
	FrameProfiler::Scope ReflectionScope(FrameProfiler::Buck_PassReflection);
	WaterReflectionPlane::BeginReflectionPass(this);
	UInt32 Result = (this->*ReflectionPass)(Arg1, Arg2);
	WaterReflectionPlane::AfterReflectionPass(this);
	return Result;

}
#endif

float (__thiscall RenderHook::* FarPlane)();
float (__thiscall RenderHook::* TrackFarPlane)();
float RenderHook::TrackFarPlane() {
	
	float r = (this->*FarPlane)();

	if (TheSettingManager->SettingsMain.Main.FarPlaneDistance && r == 283840.0f) r = TheSettingManager->SettingsMain.Main.FarPlaneDistance;
	return r;

}

// [GrassOrderDbg] TEMPORARY spike instrumentation (grass/water draw-order research).
// Armed for one WorldSceneGraph render by the Develop.LogShaders key: logs every shader pass in
// draw order, plus engine call-site addresses for the first few GRASS and WATER passes so the
// engine function that schedules grass after water can be located. Remove when the spike concludes.
static bool	GrassOrderCapture = false;

// "The main WorldSceneGraph render is on the stack" lives on ShaderManager (InMainScenePass), not
// here, because ShaderRecord::SetCT needs it too. Written below in TrackRenderObject; see the
// declaration in ShaderManager.h for what it protects and why the per-scene latches cannot do it
// alone.

// [ShellDraw] / [ShellWater] retained diagnostics, gated behind Develop.NearShellDebug so they cost
// nothing in normal play. Kept deliberately: between them they root-caused four of this feature's
// defects, and they are the only way to see the shell's draw stream. Counters reset per frame at
// far-pass entry.
static int		ShellDrawLogCount	= 0;
static int		FarWaterLogCount	= 0;

// Sampler registers that shell-pass water draws had TESR_DepthBufferPreWater bound to in place of
// TESR_DepthBuffer, one bit per register, so every one of them is put back when the shell ends.
// A bitmask and not a single index: today all eight numbered WATER*.pso bind TESR_DepthBuffer to
// exactly one sampler (s6), but nothing enforces that, and a shader that bound it twice would leave
// the second sampler pointing at the pre-water texture for the rest of the frame - exactly the leak
// into the off-screen reflection render that the restore exists to prevent. 0 = nothing swapped.
static UInt32	ShellWaterDepthSamplers	= 0;

// The shell's once-per-frame preparation for its own water draws has run: its TESR_RenderedBuffer
// capture and its TESR_DepthBufferPreWater clamp, both of which have to land at the same instant -
// after the shell's opaque, detail and grass draws and before any of its water. Armed at the start
// of the shell, latched at the shell's first NEAR-water draw. Read and written only at PassNear.
static bool		ShellNearWaterPrepDone = false;

// The shell's sun and point shadow apply has run this frame. Armed with ShellNearWaterPrepDone.
static bool		ShellShadowsApplied = false;

static int	GrassOrderSeq = 0;
static int	GrassOrderGrassTraces = 0;
static int	GrassOrderWaterTraces = 0;

static void GrassOrderLogTrace(const char* Tag, void* Ra, NiPropertyState* PropertyState) {

	NiAlphaProperty* Alpha = PropertyState ? (NiAlphaProperty*)PropertyState->prop[0] : NULL;
	NiProperty* ZBuf = PropertyState ? PropertyState->prop[9] : NULL;
	Logger::Log("[GrassOrderDbg] TRACE %s ra=%08X alphaFlags=%04X alphaRef=%d zFlags=%04X", Tag, (UInt32)Ra,
		Alpha ? Alpha->flags : 0xFFFF, Alpha ? (int)Alpha->alphaTestRef : -1, ZBuf ? *(UInt16*)((UInt8*)ZBuf + 0x18) : 0xFFFF);

	void* Frames[24];
	USHORT Count = CaptureStackBackTrace(0, 24, Frames, NULL);
	char Line[512];
	strcpy(Line, "[GrassOrderDbg]   bt:");
	for (USHORT i = 0; i < Count; i++) {
		char T[16];
		sprintf(T, " %08X", (UInt32)Frames[i]);
		strcat(Line, T);
	}
	Logger::Log(Line);

	// EBP-chain backtraces stop at the first FPO engine frame, so also dump every
	// stack value in Oblivion.exe's code range (a superset of the call chain).
	UInt32* Stack = (UInt32*)&Tag;
	int Hits = 0;
	strcpy(Line, "[GrassOrderDbg]   scan:");
	for (int i = 0; i < 768 && Hits < 64; i++) {
		UInt32 V = Stack[i];
		if (V >= 0x00401000 && V < 0x00A00000) {
			char T[16];
			sprintf(T, " %08X", V);
			strcat(Line, T);
			Hits++;
			if (strlen(Line) > 460) {
				Logger::Log(Line);
				strcpy(Line, "[GrassOrderDbg]   scan:");
			}
		}
	}
	Logger::Log(Line);

}

// [ActorDraws] retained diagnostic, armed by the Develop.LogShaders key for one frame: from one main
// scene render to the next, so the first-person, shell and reflection renders are included. Logs
// every draw whose geometry hangs under a loaded actor's root node, then each shader pair actors used
// and whether OR overrides it. Sizes the shader work for any per-actor material effect.
// Also logs every OR/stock shader pairing drawn in the frame ([ShaderPairs]).

/// One loaded actor's scene-graph root, captured when the capture is armed.
struct ActorDrawRoot {
	NiNode*	Root;
	UInt32	RefID;
	bool	FirstPerson;
};

/// One vertex/pixel shader pair seen on actor draws during the capture.
struct ActorShaderPair {
	NiD3DVertexShaderEx*	VertexShader;
	NiD3DPixelShaderEx*		PixelShader;
	int						Draws;
	int						Skinned;
	int						Blended;
};

/// A vertex/pixel shader pair seen during the capture where only one of the two is an OR override.
struct MismatchedShaderPair {
	NiD3DVertexShaderEx*	VertexShader;
	NiD3DPixelShaderEx*		PixelShader;
};

static bool							ActorDrawCapture = false;
static int							ActorDrawCount = 0;
static std::vector<ActorDrawRoot>	ActorDrawRoots;
static std::vector<ActorShaderPair>	ActorShaderPairs;
static std::vector<MismatchedShaderPair>	MismatchedShaderPairs;

static void AddActorDrawRoots(TESObjectCELL* Cell) {

	if (!Cell) return;
	for (TList<TESObjectREFR>::Entry* Entry = &Cell->objectList.First; Entry; Entry = Entry->next) {
		TESObjectREFR* Ref = Entry->item;
		NiNode* Node;
		if (!Ref || Ref == Player || !Ref->baseForm || !(Node = Ref->GetNode())) continue;
		UInt8 TypeID = Ref->baseForm->formType;
		if (TypeID < TESForm::FormType::kFormType_NPC || TypeID > TESForm::FormType::kFormType_LeveledCreature) continue;
		ActorDrawRoots.push_back({ Node, Ref->refID, false });
		float dx = Ref->pos.x - Player->pos.x, dy = Ref->pos.y - Player->pos.y, dz = Ref->pos.z - Player->pos.z;
		Logger::Log("[ActorDraws] actor ref=%08X base=%08X type=%d dist=%.0f", Ref->refID, Ref->baseForm->refID, TypeID, sqrtf(dx * dx + dy * dy + dz * dz));
	}

}

static void ArmActorDrawCapture() {

	ActorDrawRoots.clear();
	ActorShaderPairs.clear();
	MismatchedShaderPairs.clear();
	ActorDrawCount = 0;
	Logger::Log("[ActorDraws] ==== capture start: %d actor normal roots, point actor casters %d/%d/%d/%d ====",
		(int)TheShadowManager->ActorNormalRoots.size(),
		(int)TheShadowManager->CubeMapActorMap[0].size(), (int)TheShadowManager->CubeMapActorMap[1].size(),
		(int)TheShadowManager->CubeMapActorMap[2].size(), (int)TheShadowManager->CubeMapActorMap[3].size());
	if (NiNode* Node = Player->GetNode()) ActorDrawRoots.push_back({ Node, Player->refID, false });
	if (Player->firstPersonNiNode) ActorDrawRoots.push_back({ Player->firstPersonNiNode, Player->refID, true });
	if (Player->GetWorldSpace()) {
		for (UInt32 x = 0; x < *SettingGridsToLoad; x++)
			for (UInt32 y = 0; y < *SettingGridsToLoad; y++)
				AddActorDrawRoots(Tes->gridCellArray->GetCell(x, y));
	}
	else {
		AddActorDrawRoots(Player->parentCell);
	}
	ActorDrawCapture = true;

}

static void FinishActorDrawCapture() {

	ActorDrawCapture = false;
	Logger::Log("[ActorDraws] ==== capture end: %d actor draws, %d shader pairs ====", ActorDrawCount, (int)ActorShaderPairs.size());
	Logger::Log("[ShaderPairs] %d mismatched pairs", (int)MismatchedShaderPairs.size());
	MismatchedShaderPairs.clear();
	for (const ActorShaderPair& Pair : ActorShaderPairs) {
		Logger::Log("[ActorDraws] pair VS=%s (%s) PS=%s (%s) draws=%d skinned=%d blended=%d",
			Pair.VertexShader->ShaderName, Pair.VertexShader->ShaderProg ? "OR" : "vanilla",
			Pair.PixelShader->ShaderName, Pair.PixelShader->ShaderProg ? "OR" : "vanilla",
			Pair.Draws, Pair.Skinned, Pair.Blended);
	}
	ActorDrawRoots.clear();
	ActorShaderPairs.clear();

}

static const ActorDrawRoot* FindActorDrawRoot(NiAVObject* Object) {

	for (; Object; Object = Object->m_parent) {
		for (const ActorDrawRoot& Root : ActorDrawRoots)
			if (Root.Root == Object) return &Root;
	}
	return NULL;

}

// OR compiles every override as shader model 3, and D3D9 pairs model 3 only with model 3. Logs once
// per capture each pair in which one shader is overridden and the other is stock. Stock SM3* shaders
// are already model 3, so pairs naming them are legal.
static void LogShaderPairMismatch(NiD3DVertexShaderEx* VertexShader, NiD3DPixelShaderEx* PixelShader) {

	if ((VertexShader->ShaderProg != NULL) == (PixelShader->ShaderProg != NULL)) return;
	for (const MismatchedShaderPair& Pair : MismatchedShaderPairs)
		if (Pair.VertexShader == VertexShader && Pair.PixelShader == PixelShader) return;
	MismatchedShaderPairs.push_back({ VertexShader, PixelShader });
	Logger::Log("[ShaderPairs] mismatch VS=%s%s PS=%s%s",
		VertexShader->ShaderName, VertexShader->ShaderProg ? "" : "(v)",
		PixelShader->ShaderName, PixelShader->ShaderProg ? "" : "(v)");

}

static void LogActorDraw(NiGeometry* Geometry, NiSkinInstance* SkinInstance, NiD3DVertexShaderEx* VertexShader, NiD3DPixelShaderEx* PixelShader, NiDX9RenderState* RenderState) {

	const ActorDrawRoot* Root = FindActorDrawRoot(Geometry);
	if (!Root) return;

	bool Blended = RenderState->GetRenderState(D3DRS_ALPHABLENDENABLE) != 0;
	const char* Scene = *kIsRenderingWaterReflections ? "reflection" :
		TheShaderManager->InMainScenePass ? "main" :
		RenderManager::CurrentPass == RenderManager::PassNear ? "shell" : "other";
	bool ZWrite = RenderState->GetRenderState(D3DRS_ZWRITEENABLE) != 0;
	Logger::Log("[ActorDraws] %04d ref=%08X%s geo=%s VS=%s%s PS=%s%s skin=%d rootParent=%d blend=%d src=%d dst=%d zfunc=%d scene=%s wet=%.2f normalWriter=%d normalRoot=%d zwrite=%d",
		++ActorDrawCount, Root->RefID, Root->FirstPerson ? " (1st)" : "",
		Geometry->m_pcName ? Geometry->m_pcName : "-",
		VertexShader->ShaderName, VertexShader->ShaderProg ? "" : "(v)",
		PixelShader->ShaderName, PixelShader->ShaderProg ? "" : "(v)",
		SkinInstance ? 1 : 0, SkinInstance && SkinInstance->RootParent == Root->Root ? 1 : 0,
		Blended ? 1 : 0, (int)RenderState->GetRenderState(D3DRS_SRCBLEND), (int)RenderState->GetRenderState(D3DRS_DESTBLEND),
		(int)RenderState->GetRenderState(D3DRS_ZFUNC), Scene, GetDrawWetness(Geometry),
		PixelShader->isActorNormalWriter ? 1 : 0, TheShadowManager->IsActorNormalDraw(Geometry) ? 1 : 0, ZWrite ? 1 : 0);

	for (ActorShaderPair& Pair : ActorShaderPairs) {
		if (Pair.VertexShader == VertexShader && Pair.PixelShader == PixelShader) {
			Pair.Draws++;
			Pair.Skinned += SkinInstance ? 1 : 0;
			Pair.Blended += Blended ? 1 : 0;
			return;
		}
	}
	ActorShaderPairs.push_back({ VertexShader, PixelShader, 1, SkinInstance ? 1 : 0, Blended ? 1 : 0 });

}

// SKY* vertex shaders write no depth in the near shell: they pin z == w or sit far beyond M, and the
// shell's depth clear rejects both.
static bool IsSkyShader(NiD3DVertexShaderEx* VertexShader) {

	return VertexShader && VertexShader->ShaderName && !memcmp(VertexShader->ShaderName, "SKY", 3);

}

// Logs one draw of the near-shell diagnostics, with the render state it inherits from the previous
// draw. pin=1 marks the SKY* draws that are excluded from ShellDraws.
static void LogShellPassDraw(const char* Tag, int Index, NiGeometry* Geometry, NiTransform* WorldTransform, NiD3DVertexShaderEx* VertexShader, NiD3DPixelShaderEx* PixelShader, NiDX9RenderState* RenderState) {

	float Dist = 0.0f;
	if (WorldTransform) {
		NiPoint3& CamPos = WorldSceneGraph->camera->m_worldTransform.pos;
		float dx = WorldTransform->pos.x - CamPos.x;
		float dy = WorldTransform->pos.y - CamPos.y;
		float dz = WorldTransform->pos.z - CamPos.z;
		Dist = sqrtf(dx * dx + dy * dy + dz * dz);
	}
	Logger::Log("%s %04d VS=%s PS=%s Geo=%s skin=%d pin=%d cweIn=%d dist=%.1f ZEnable=%d ZWrite=%d ZFunc=%d",
		Tag, Index,
		VertexShader && VertexShader->ShaderName ? VertexShader->ShaderName : "-",
		PixelShader && PixelShader->ShaderName ? PixelShader->ShaderName : "-",
		Geometry && Geometry->m_pcName ? Geometry->m_pcName : "-",
		VertexShader && VertexShader->isSkin ? 1 : 0,
		IsSkyShader(VertexShader) ? 1 : 0,
		RenderState->GetRenderState(D3DRS_COLORWRITEENABLE),
		Dist,
		RenderState->GetRenderState(D3DRS_ZENABLE),
		RenderState->GetRenderState(D3DRS_ZWRITEENABLE),
		RenderState->GetRenderState(D3DRS_ZFUNC));

}

// Shadows the shell once per frame, at whichever comes first: its first near-water draw (so the water
// refracts the shadowed shell), its first sorted blended list, or its end. Mist and particles write no
// depth, so an apply after them would darken them by the shadows on whatever lies behind.
static void ApplyShellShadows(const char* When) {

	if (ShellShadowsApplied) return;
	ShellShadowsApplied = true;
	if (TheSettingManager->SettingsMain.Develop.NearShellDebug) Logger::Log("[ShellDraw] ---- shell shadow apply (%s, after %d draws) ----", When, ShellDrawLogCount);
	TheShaderManager->RenderShadowsMidScene(true);

}

// Runs at the shell's first near-water draw and gives its water what the far pass gave its own: a
// TESR_RenderedBuffer capture that contains the shell's geometry, masked to the shell's coverage,
// and a TESR_DepthBufferPreWater clamped to M under that coverage. Without them, submerged
// first-person arms vanish, or shade as if lying on the lake bottom.
static void PrepareShellNearWater() {

	FrameProfiler::Scope ShellWaterScope(FrameProfiler::Buck_HookShellWater);
	bool MaskResolved = TheShaderManager->CaptureShellRenderedBuffer();
	bool Captured = MaskResolved;
	if (!Captured && TheRenderManager->currentRTGroup && TheShaderManager->RenderedSurface) {
		TheRenderManager->device->StretchRect(TheRenderManager->currentRTGroup->RenderTargets[0]->data->Surface, NULL, TheShaderManager->RenderedSurface, NULL, D3DTEXF_NONE);
		Captured = true;
	}
	// Close the SetCT colour latch only if something captured: a far pass with no
	// water draw leaves it open, and a later fire would capture over the water.
	if (Captured) TheShaderManager->RenderedBufferFilled = true;
	TheShaderManager->FlattenShellPreWaterDepth(MaskResolved);

}

// Shell water must never sample TESR_DepthBuffer: it holds the far pass's own water surface, cut open
// at M, and water's offset depth taps land on it along that edge. Rebinds those samplers to
// TESR_DepthBufferPreWater (same (M, F) encoding, no water in it) for this draw. Per draw because
// SetCT only runs when the shader handle changes. The WATER prefix test also matches WATERHMAP*,
// harmlessly: those shaders do not declare the depth buffer.
static void BindShellWaterPreWaterDepth(NiD3DPixelShaderEx* PixelShader) {

	if (!PixelShader->ShaderProg || !TheRenderManager->DepthTexturePreWater || !PixelShader->ShaderName || memcmp(PixelShader->ShaderName, "WATER", 5)) return;
	ShaderValue* Values = PixelShader->ShaderProg->TextureShaderValues;
	for (UInt32 c = 0; c < PixelShader->ShaderProg->TextureShaderValuesCount; c++) {
		if (Values[c].Texture && Values[c].Texture->Texture == TheRenderManager->DepthTexture && Values[c].RegisterIndex < 16) {
			TheRenderManager->device->SetTexture(Values[c].RegisterIndex, TheRenderManager->DepthTexturePreWater);
			ShellWaterDepthSamplers |= 1 << Values[c].RegisterIndex;
		}
	}

}

// Undoes BindShellWaterPreWaterDepth before anything else inherits the binding, notably the water
// reflection render, which re-binds water shaders later without necessarily re-running SetCT.
static void RestoreShellWaterDepthSamplers() {

	for (UInt32 s = 0; s < 16; s++) {
		if (ShellWaterDepthSamplers & (1 << s)) TheRenderManager->device->SetTexture(s, TheRenderManager->DepthTexture);
	}
	ShellWaterDepthSamplers = 0;

}

/// Cached model size of one grass batch's geometry data. Vertices and BoundRadius detect a freed
/// pointer reused by a different model.
struct GrassModelCacheEntry {
	UInt16				Vertices;
	float				BoundRadius;
	GrassModelMetrics	Metrics;
};
static std::map<NiGeometryData*, GrassModelCacheEntry> GrassModelCache;
static std::map<int, bool> GrassModelHeightsLogged;

GrassModelMetrics GetGrassModelMetrics(NiGeometry* Geometry) {

	NiGeometryData* Data = Geometry->geomData;
	if (!Data) return { FLT_MAX, 0.0f };

	auto Cached = GrassModelCache.find(Data);
	if (Cached != GrassModelCache.end() && Cached->second.Vertices == Data->Vertices && Cached->second.BoundRadius == Data->Bound.Radius)
		return Cached->second.Metrics;

	GrassModelMetrics Metrics = { Data->Bound.Center.z + Data->Bound.Radius, Data->Bound.Radius };
	bool FromVertices = Data->Vertex && Data->Vertices;
	if (FromVertices) {
		float HalfWidthSq = 0.0f;
		Metrics.Height = -FLT_MAX;
		for (UInt32 i = 0; i < Data->Vertices; i++) {
			const NiPoint3& Vertex = Data->Vertex[i];
			Metrics.Height = max(Metrics.Height, Vertex.z);
			HalfWidthSq = max(HalfWidthSq, Vertex.x * Vertex.x + Vertex.y * Vertex.y);
		}
		Metrics.HalfWidth = sqrtf(HalfWidthSq);
	}

	if (GrassModelCache.size() >= 4096) GrassModelCache.clear();
	GrassModelCache[Data] = { Data->Vertices, Data->Bound.Radius, Metrics };

	int HeightKey = (int)(Metrics.Height * 10.0f);
	if (GrassModelHeightsLogged.size() < 64 && GrassModelHeightsLogged.find(HeightKey) == GrassModelHeightsLogged.end()) {
		GrassModelHeightsLogged[HeightKey] = true;
		Logger::Log("[Groundcover] %s verts=%u bound=(z %.1f r %.1f) height=%.1f halfWidth=%.1f from %s -> %s",
			Geometry->m_pcName ? Geometry->m_pcName : "-", Data->Vertices, Data->Bound.Center.z, Data->Bound.Radius,
			Metrics.Height, Metrics.HalfWidth, FromVertices ? "vertices" : "bound", Metrics.Height <= TheSettingManager->SettingsGrass.GroundcoverMaxHeight ? "groundcover" : "grass");
	}
	return Metrics;

}

// Model-space height of a grass batch's model: the highest vertex when the CPU copy is kept,
// otherwise the top of the bounding sphere (an overestimate for wide, flat models).
static float GetGrassModelHeight(NiGeometry* Geometry) {

	return GetGrassModelMetrics(Geometry).Height;

}

/// The XY footprint of a grass batch's instances in world coordinates (grass geometry has an identity transform).
struct GrassBatchBounds {
	float MinX, MinY, MaxX, MaxY;
};

// Reads the instance array TallGrassShader stages for this geometry: [prop+0x9C] holds the float4
// array at +0x10 and its UInt16 count at +0x0C. Unused slots are all zero and sit at the tail.
// Returns false when the batch has no instances to bound.
static bool GetGrassBatchBounds(void* GrassProperty, GrassBatchBounds& Bounds) {

	UInt8* Batch = GrassProperty ? *(UInt8**)((UInt8*)GrassProperty + 0x9C) : NULL;
	if (!Batch) return false;
	UInt16 Count = *(UInt16*)(Batch + 0x0C);
	const float* Instances = *(const float**)(Batch + 0x10);
	if (!Instances) return false;

	Bounds.MinX = Bounds.MinY = FLT_MAX;
	Bounds.MaxX = Bounds.MaxY = -FLT_MAX;
	for (UInt16 i = 0; i < Count; i++) {
		const float* Instance = Instances + i * 4;
		if (Instance[0] == 0.0f && Instance[1] == 0.0f) continue;
		Bounds.MinX = min(Bounds.MinX, Instance[0]);
		Bounds.MaxX = max(Bounds.MaxX, Instance[0]);
		Bounds.MinY = min(Bounds.MinY, Instance[1]);
		Bounds.MaxY = max(Bounds.MaxY, Instance[1]);
	}
	return Bounds.MinX <= Bounds.MaxX;

}

// Sets the per-geometry grass constants: tall grass's trail-bend flag and strengths (VS c253) and
// groundcover's press strength and model height (PS c32). A batch whose trail footprint is unknown
// counts as reached. Each value is also stored in ShaderConst, so a later SetCT re-uploads the same thing.
static void SetGrassCollisionConstants(NiGeometry* Geometry, void* GrassProperty) {

	ShaderConstants::GrassStruct& Grass = TheShaderManager->ShaderConst.Grass;
	const SettingsGrassStruct& Settings = TheSettingManager->SettingsGrass;
	float ModelHeight = GetGrassModelHeight(Geometry);
	bool Groundcover = ModelHeight <= Settings.GroundcoverMaxHeight;
	bool Pressed = Groundcover && Settings.GroundcoverPress && Settings.CollisionEnabled;

	bool TallWanted = Settings.CollisionEnabled && !Groundcover && GrassTrail::TallEnabled();
	bool GroundWanted = Pressed && GrassTrail::GroundEnabled();
	GrassBatchBounds Bounds;
	bool Known = (TallWanted || GroundWanted) && GetGrassBatchBounds(GrassProperty, Bounds);

	bool TallReached = TallWanted && (!Known || GrassTrail::TallReaches(Bounds.MinX, Bounds.MinY, Bounds.MaxX, Bounds.MaxY));
	Grass.CollisionParams.w = TallReached ? 1.0f : 0.0f;
	TheRenderManager->device->SetVertexShaderConstantF(253, (const float*)&Grass.CollisionParams, 1);

	bool GroundReached = GroundWanted && (!Known || GrassTrail::GroundReaches(Bounds.MinX, Bounds.MinY, Bounds.MaxX, Bounds.MaxY));
	// At 1 the press centre would squash to zero height.
	Grass.GroundcoverPress.y = GroundReached ? min(Settings.GroundcoverPressStrength, 0.9f) : 0.0f;
	Grass.GroundcoverPress.w = ModelHeight;
	TheRenderManager->device->SetPixelShaderConstantF(32, (const float*)&Grass.GroundcoverPress, 1);

}

// FrameProfiler grass counters for one main-pass batch: [prop+0x9C] is the batch, +0x0E its used
// count, +0x04 the per-type model info whose +0x34 is triangles per instance. The distance buckets
// walk every instance, so they run only at ProfileFrame = 2.
static void CountGrassBatch(void* GrassProperty) {

	UInt8* Batch = GrassProperty ? *(UInt8**)((UInt8*)GrassProperty + 0x9C) : NULL;
	if (!Batch) return;
	UInt16 Used = *(UInt16*)(Batch + 0x0E);
	UInt8* ModelInfo = *(UInt8**)(Batch + 0x04);
	UInt16 TrisPerInstance = ModelInfo ? *(UInt16*)(ModelInfo + 0x34) : 0;
	FrameProfiler::Count(FrameProfiler::Cnt_GrassBatches);
	FrameProfiler::Count(FrameProfiler::Cnt_GrassInstances, Used);
	FrameProfiler::Count(FrameProfiler::Cnt_GrassTris, (unsigned int)Used * TrisPerInstance);

	const float* Instances = *(const float**)(Batch + 0x10);
	if (!FrameProfiler::ShaderDetail || !Instances) return;
	const D3DXVECTOR4& Camera = TheRenderManager->CameraPosition;
	unsigned int Buckets[5] = {};
	float NearestSq = FLT_MAX;
	for (UInt16 i = 0; i < Used; i++) {
		const float* Instance = Instances + i * 4;
		float Dx = Instance[0] - Camera.x;
		float Dy = Instance[1] - Camera.y;
		float DistSq = Dx * Dx + Dy * Dy;
		NearestSq = min(NearestSq, DistSq);
		Buckets[DistSq < 1000.0f * 1000.0f ? 0 : DistSq < 3000.0f * 3000.0f ? 1 : DistSq < 6000.0f * 6000.0f ? 2 : DistSq < 9000.0f * 9000.0f ? 3 : 4]++;
	}
	for (int b = 0; b < 5; b++) FrameProfiler::Count(FrameProfiler::Cnt_GrassNear1k + b, Buckets[b]);

	// One GPU segment per batch, grouped by its nearest blade: near batches are where overdraw lives.
	static const char* const ClassNames[4] = { "grass b<1k", "grass b1-3k", "grass b3-6k", "grass b>6k" };
	static const char TailKey = 0;
	int Class = NearestSq < 1000.0f * 1000.0f ? 0 : NearestSq < 3000.0f * 3000.0f ? 1 : NearestSq < 6000.0f * 6000.0f ? 2 : 3;
	FrameProfiler::SetGrassTailKey(&TailKey, "grass tail+gap");
	FrameProfiler::GpuShaderSegment(&ClassNames[Class], ClassNames[Class], "-", FrameProfiler::Seg_Grass | FrameProfiler::Seg_GrassBatch);

}

/// TallGrassShader's per-geometry instance staging: thiscall (Geometry, TallGrassShaderProperty*),
/// ret 8. The grass batch driver (0x7F7680) runs SetupShaderPrograms only for a batch's first
/// geometry, but reaches this for every one, directly or through TallGrassShader slot 11.
static const UInt32 kSetupGrassInstances = 0x007E6A90;

class GrassInstanceHook {
public:
	void TrackSetupGrassInstances(NiGeometry* Geometry, void* GrassProperty);
};

void (__thiscall GrassInstanceHook::* SetupGrassInstances)(NiGeometry*, void*);
void (__thiscall GrassInstanceHook::* TrackSetupGrassInstancesPtr)(NiGeometry*, void*);
void GrassInstanceHook::TrackSetupGrassInstances(NiGeometry* Geometry, void* GrassProperty) {

	(this->*SetupGrassInstances)(Geometry, GrassProperty);
	if (Geometry && Geometry->geomData) SetGrassCollisionConstants(Geometry, GrassProperty);
	if (FrameProfiler::Active && TheShaderManager->InMainScenePass) CountGrassBatch(GrassProperty);

}

/// BSShaderAccumulator's back-to-front sorted-list draw: thiscall, no arguments. Its only callers are in
/// FinishAccumulating (0x7AE070), after the opaque pass groups, grass and water, once per sorted list.
/// Alpha-blended geometry lands in those lists (RegisterObject 0x7AD270), mist and particles included.
static const UInt32 kRenderSortedList = 0x007ACF40;

/// The part of BSShaderAccumulator that 0x7ACF40 draws from, from the last item to the first.
struct SortedAlphaList {
	UInt8			unk00[0x20];
	UInt32			Count;			// 20
	UInt32			Capacity;		// 24
	NiGeometry**	Items;			// 28 farthest last
	float*			Depths;			// 2C
	UInt8			unk30[0x28];
	UInt32			GroupCount;		// 58 grouped geometry, drawn once an item is nearer
};
assert(sizeof(SortedAlphaList) == 0x05C);

/// Alpha at or below which a shadowed blended surface is not drawn: the value vanilla thatch edges use.
static const UInt32 kShadowedBlendAlphaRef = 10;
/// The current draws are the ones ShaderManager::EndBlendedShadows will shade.
static bool DrawingShadowedBlends = false;

class AccumulatorHook {
public:
	void TrackRenderSortedList();
	bool RenderShadowedBlends();
};

/// ApplyShadowedBlendAlphaTest turned the alpha test on for the last draw.
static bool ShadowedBlendTestForced = false;

/// Gives a shadowed blended draw an alpha test when its mesh has none: it would write depth in its
/// transparent gaps too, shadowing whatever shows through them. Only for the pass that writes depth, since
/// the alpha of the additive passes after it is not opacity. Must follow the engine's own state setup.
static void ApplyShadowedBlendAlphaTest(NiPropertyState* PropertyState) {

	NiDX9RenderState* RenderState = TheRenderManager->renderState;
	NiAlphaProperty* Alpha = PropertyState ? (NiAlphaProperty*)PropertyState->prop[NiProperty::kType_Alpha] : NULL;
	bool HasTest = !Alpha || (Alpha->flags & NiAlphaProperty::TEST_ENABLE_MASK);
	bool Force = !HasTest && RenderState->GetRenderState(D3DRS_ZWRITEENABLE) && RenderState->GetRenderState(D3DRS_ALPHABLENDENABLE) &&
		RenderState->GetRenderState(D3DRS_SRCBLEND) == D3DBLEND_SRCALPHA && RenderState->GetRenderState(D3DRS_DESTBLEND) == D3DBLEND_INVSRCALPHA;
	if (Force) {
		RenderState->SetRenderState(D3DRS_ALPHATESTENABLE, TRUE, 0);
		RenderState->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATER, 0);
		RenderState->SetRenderState(D3DRS_ALPHAREF, kShadowedBlendAlphaRef, 0);
	}
	else if (ShadowedBlendTestForced && !HasTest) {
		RenderState->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE, 0);
	}
	ShadowedBlendTestForced = Force;

}

/// Whether a sorted geometry is a lit surface that writes depth, so the shadow apply can find it: hair,
/// thatch edges. Mist, particles, glows, decals, refraction and anything fading are not.
static bool IsShadowedBlend(NiGeometry* Geometry) {

	if (!Geometry || !Geometry->propertyState) return false;
	NiAlphaProperty* Alpha = (NiAlphaProperty*)Geometry->GetProperty(NiProperty::kType_Alpha);
	NiProperty* ZBuffer = Geometry->GetProperty(NiProperty::kType_ZBuffer);
	BSShaderProperty* Shader = (BSShaderProperty*)Geometry->GetProperty(NiProperty::kType_Lighting);
	if (!Alpha || !Shader) return false;

	const UInt16 BlendMask = NiAlphaProperty::ALPHA_BLEND_MASK | NiAlphaProperty::SRC_BLEND_MASK | NiAlphaProperty::DEST_BLEND_MASK;
	const UInt16 AlphaBlend = NiAlphaProperty::ALPHA_BLEND_MASK | (6 << NiAlphaProperty::SRC_BLEND_POS) | (7 << NiAlphaProperty::DEST_BLEND_POS);
	const UInt32 Excluded = BSShaderProperty::kSimpleRefraction | BSShaderProperty::kComplexRefraction |
		BSShaderProperty::kDecalSinglePass | BSShaderProperty::kDynDecalSinglePass;
	if ((Alpha->flags & BlendMask) != AlphaBlend) return false;
	if (ZBuffer && (*(UInt16*)((UInt8*)ZBuffer + 0x18) & 3) != 3) return false;
	return Shader->IsLightingProperty() && Shader->alpha >= 1.0f && !(Shader->passInfo & Excluded);

}

void (__thiscall AccumulatorHook::* RenderSortedList)();
void (__thiscall AccumulatorHook::* TrackRenderSortedListPtr)();
void AccumulatorHook::TrackRenderSortedList() {

	WaterReflectionPlane::EndQuery();
	// Before any blended draw: window glass writes depth, which would hide everything behind it.
	if (TheShaderManager->InMainScenePass) IssueOcclusionQueries();
	TheShaderManager->RenderBeforeSortedAlpha();
	if (RenderManager::CurrentPass == RenderManager::PassNear) ApplyShellShadows("first sorted list");
	if (!RenderShadowedBlends()) (this->*RenderSortedList)();

}

/// Draws the list in two halves: the surfaces IsShadowedBlend picks, which are then shadowed, and the rest
/// over them, so mist and particles are not darkened by the shadows on what lies behind. Each half keeps
/// its back-to-front order. Returns false, with nothing drawn, when the list needs no split.
bool AccumulatorHook::RenderShadowedBlends() {

	static std::vector<NiGeometry*> Items;
	static std::vector<float> Depths;
	static std::vector<bool> Shadowed;

	if (!TheShaderManager->InMainScenePass && RenderManager::CurrentPass != RenderManager::PassNear) return false;
	SortedAlphaList* List = (SortedAlphaList*)this;
	const UInt32 Count = List->Count;
	if (!Count || !List->Items || !List->Depths) return false;

	Shadowed.resize(Count);
	bool Any = false;
	for (UInt32 i = 0; i < Count; i++) {
		Shadowed[i] = IsShadowedBlend(List->Items[i]);
		Any |= Shadowed[i];
	}
	if (!Any || !TheShaderManager->BeginBlendedShadows()) return false;

	Items.assign(List->Items, List->Items + Count);
	Depths.assign(List->Depths, List->Depths + Count);
	auto Select = [&](bool Which) {
		List->Count = 0;
		for (UInt32 i = 0; i < Count; i++) {
			if (Shadowed[i] != Which) continue;
			List->Items[List->Count] = Items[i];
			List->Depths[List->Count++] = Depths[i];
		}
	};

	// Grouped geometry blends without depth, so it waits for the second half.
	const UInt32 GroupCount = List->GroupCount;
	List->GroupCount = 0;
	Select(true);
	DrawingShadowedBlends = true;
	(this->*RenderSortedList)();
	DrawingShadowedBlends = false;
	if (ShadowedBlendTestForced) TheRenderManager->renderState->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE, 0);
	ShadowedBlendTestForced = false;
	List->GroupCount = GroupCount;
	TheShaderManager->EndBlendedShadows();

	Select(false);
	(this->*RenderSortedList)();

	std::copy(Items.begin(), Items.end(), List->Items);
	std::copy(Depths.begin(), Depths.end(), List->Depths);
	List->Count = Count;
	return true;

}

UInt32 (__thiscall RenderHook::* SetupShaderPrograms)(NiGeometry*, NiSkinInstance*, NiSkinPartition::Partition*, NiGeometryBufferData*, NiPropertyState*, NiDynamicEffectState*, NiTransform*, UInt32);
UInt32 (__thiscall RenderHook::* TrackSetupShaderPrograms)(NiGeometry*, NiSkinInstance*, NiSkinPartition::Partition*, NiGeometryBufferData*, NiPropertyState*, NiDynamicEffectState*, NiTransform*, UInt32);
UInt32 RenderHook::TrackSetupShaderPrograms(NiGeometry* Geometry, NiSkinInstance* SkinInstance, NiSkinPartition::Partition* SkinPartition, NiGeometryBufferData* GeometryBufferData, NiPropertyState* PropertyState, NiDynamicEffectState* EffectState, NiTransform* WorldTransform, UInt32 WorldBound) {

	// The previous draw has been issued; close its water query before anything below can draw.
	WaterReflectionPlane::EndQuery();
	FrameProfiler::Scope HookScope(FrameProfiler::Buck_ShaderHook);
	FrameProfiler::Count(FrameProfiler::Cnt_Draws);
	if (FrameProfiler::Active) {
		FrameProfiler::Count(*kIsRenderingReflectionPass ? FrameProfiler::Cnt_DrawsReflection :
			TheShaderManager->InMainScenePass ? FrameProfiler::Cnt_DrawsFar :
			RenderManager::CurrentPass == RenderManager::PassNear ? FrameProfiler::Cnt_DrawsShell : FrameProfiler::Cnt_DrawsOther);
	}

	D3DMATRIX* Proj = &TheRenderManager->projMatrix;

	if (!TheShaderManager->jitterSet) {
		TheShaderManager->jitterProjectionX = Proj->_31 + TheShaderManager->ShaderConst.Jitter.x;
		TheShaderManager->jitterProjectionY = Proj->_32 + TheShaderManager->ShaderConst.Jitter.y;
		TheShaderManager->jitterSet = true;
	}

	Proj->_31 = TheShaderManager->jitterProjectionX;
	Proj->_32 = TheShaderManager->jitterProjectionY;

	NiDX9RenderState* RenderState = TheRenderManager->renderState;
	NiD3DPass* Pass = ((NiD3DShader*)this)->CurrentPass;
	NiD3DVertexShaderEx* VertexShader = (NiD3DVertexShaderEx*)Pass->VertexShader;
	NiD3DPixelShaderEx* PixelShader = (NiD3DPixelShaderEx*)Pass->PixelShader;
	const BarkShader* Bark = VertexShader && PixelShader ? BarkParallax::ForDraw(VertexShader, PixelShader) : NULL;
	NiNode* RenderWindowRootNode = *RenderWindowNode;

	// StampPassProjection is inert outside the two shell passes, where projMatrix
	// belongs to whoever set it up.
	NiProperty* ZBuffer = PropertyState ? PropertyState->prop[NiProperty::kType_ZBuffer] : NULL;
	bool DepthTested = !ZBuffer || (*(UInt16*)((UInt8*)ZBuffer + 0x18) & 1);
	RenderManager::StampPassProjection(Proj, DepthTested);
	if (RenderManager::CurrentPass == RenderManager::PassNear) {

		// Only draws that can write depth hold the post-shell flatten gate open. An
		// upper bound: a counted draw may still be depth-rejected.
		if (!IsSkyShader(VertexShader)) RenderManager::ShellDraws++;
		if (TheSettingManager->SettingsMain.Develop.NearShellDebug && ShellDrawLogCount < 128)
			LogShellPassDraw("[ShellDraw]", ++ShellDrawLogCount, Geometry, WorldTransform, VertexShader, PixelShader, RenderState);
	}
	else if (RenderManager::CurrentPass == RenderManager::PassFar) {
		if (TheSettingManager->SettingsMain.Develop.NearShellDebug && FarWaterLogCount < 12 &&
			PixelShader && PixelShader->ShaderName && !memcmp(PixelShader->ShaderName, "WATER", 5))
			LogShellPassDraw("[ShellWater]", ++FarWaterLogCount, Geometry, WorldTransform, VertexShader, PixelShader, RenderState);
	}

	if (VertexShader && PixelShader) {
		if (ActorDrawCapture) {
			LogShaderPairMismatch(VertexShader, PixelShader);
			LogActorDraw(Geometry, SkinInstance, VertexShader, PixelShader, RenderState);
		}
		if (GrassOrderCapture) { // [GrassOrderDbg]
			void* Ra = _ReturnAddress();
			GrassOrderSeq++;
			Logger::Log("[GrassOrderDbg] %04d ra=%08X pw=%d VS=%s PS=%s%s%s Geo=%s pos=(%.0f %.0f %.0f) s=%.1f", GrassOrderSeq, (UInt32)Ra,
				TheShaderManager->PreWaterDepthBufferFilled ? 1 : 0,
				VertexShader->ShaderName ? VertexShader->ShaderName : "-",
				PixelShader->ShaderName ? PixelShader->ShaderName : "-",
				Bark ? ">" : "", Bark ? Bark->Name : "",
				Geometry && Geometry->m_pcName ? Geometry->m_pcName : "-",
				WorldTransform ? WorldTransform->pos.x : 0.0f,
				WorldTransform ? WorldTransform->pos.y : 0.0f,
				WorldTransform ? WorldTransform->pos.z : 0.0f,
				WorldTransform ? WorldTransform->scale : 0.0f);
			if (VertexShader->isGrass && GrassOrderGrassTraces < 4) {
				GrassOrderGrassTraces++;
				GrassOrderLogTrace("GRASS", Ra, PropertyState);
			}
			if (PixelShader->ShaderName && !memcmp(PixelShader->ShaderName, "WATER", 5) && GrassOrderWaterTraces < 16) {
				GrassOrderWaterTraces++;
				GrassOrderLogTrace("WATER", Ra, PropertyState);
			}
		}
		if (PixelShader->ShaderProg && Pass->Stages.numObjs && Pass->Stages.data[0]->Texture) {
			TheShaderManager->ShaderConst.TextureData.x = Pass->Stages.data[0]->Texture->GetWidth();
			TheShaderManager->ShaderConst.TextureData.y = Pass->Stages.data[0]->Texture->GetHeight();
		}

		if (VertexShader->ShaderProg && TheRenderManager->renderState->GetVertexShader() != VertexShader->ShaderHandle) {
			VertexShader->ShaderProg->SetCT();
		}
		if (VertexShader->ShaderProg && VertexShader->isSun) {
			if (!memcmp(Geometry->m_pcName, "Sun Ge", 6)) {
				TheShaderManager->ShaderConst.Geometry.Toggles.x = TheSettingManager->SettingsSpecular.SunPower;
			}
			else {
				TheShaderManager->ShaderConst.Geometry.Toggles.x = 1.0f;
			}
			VertexShader->ShaderProg->SetPerGeomCT();
		}

		if (VertexShader->ShaderProg && VertexShader->isEyePosition) {
			NiPoint3 eye = Geometry->GetEye(&WorldSceneGraph->camera->m_worldTransform.pos);
			eye = Geometry->m_worldTransform.rot < eye;
			D3DXVECTOR4 e = D3DXVECTOR4(eye.x, eye.y, eye.z, 1.0f);
			TheShaderManager->ShaderConst.Specular.EyePosition = e;
			VertexShader->ShaderProg->SetPerGeomCT();
		}

#if defined(OBLIVION)
		// Every flagged draw uploads, so a wet value never carries over to the next draw.
		if (!Bark && PixelShader->ShaderProg && PixelShader->isWetActor) {
			TheShaderManager->ShaderConst.WetActor.Geometry.x = GetDrawWetness(Geometry);
			TheShaderManager->ShaderConst.WetActor.Geometry.y = (VertexShader->hasNewHalfVector && VertexShader->ShaderProg) ? 0.0f : 1.0f;
		}
#endif
		if (!Bark && PixelShader->ShaderProg && PixelShader->isSkin) { //TODO this condition isnt quite right for all tree situations but it just so happens to work
			TheShaderManager->ShaderConst.Geometry.Toggles.x = VertexShader->isSkin ? 1.0f : 0.0f;
			TheShaderManager->ShaderConst.Geometry.Toggles.y = VertexShader->isTree ? 1.0f : 0.0f;
			PixelShader->ShaderProg->SetPerGeomCT();
		}
#if defined(OBLIVION)
		else if (!Bark && PixelShader->ShaderProg && PixelShader->isWetActor) {
			PixelShader->ShaderProg->SetPerGeomCT();
		}
#endif

		if (PixelShader->isRefraction) {
			RenderState->SetRenderState(D3DRS_ZWRITEENABLE, FALSE, 0);
		}

#if defined(OBLIVION)
		// Side channel on RT1, main scene only (far pass or near shell): POM relief, actor normals and the
		// distant water mark from opaque first passes, or a blended land layer if the target can blend.
		// Must precede the mid-scene apply; the shell overwrites it where its geometry covers the far pass.
		bool OpaqueFirstPass = RenderState->GetRenderState(D3DRS_ZWRITEENABLE) && !RenderState->GetRenderState(D3DRS_ALPHABLENDENABLE);
		bool SceneSideChannel = TheShaderManager->InMainScenePass || RenderManager::CurrentPass == RenderManager::PassNear;
		// ShaderProg: only our override writes COLOR1, and the menu can load or unload it at runtime.
		bool WritesSideChannel = Bark ? Bark->WritesRelief && OpaqueFirstPass : PixelShader->ShaderProg &&
			(((PixelShader->isPOMShadowWriter || PixelShader->isDistantWaterWriter) && OpaqueFirstPass) ||
			 (PixelShader->isPOMShadowBlender && TheShaderManager->POMDepthBlendable) ||
			 (PixelShader->isActorNormalWriter && OpaqueFirstPass && TheShadowManager->IsActorNormalDraw(Geometry)));
		TheShaderManager->BindPOMDepth(SceneSideChannel && WritesSideChannel);
#endif

		// Apply shadows at the main pass's first near-water draw: every receiver is
		// drawn by then and no near water yet. InMainScenePass keeps it out of the
		// water reflection render, which binds the same shaders later.
		if (TheShaderManager->InMainScenePass && !TheShaderManager->PreWaterDepthBufferFilled && PixelShader->isNearWater) {
			FrameProfiler::GpuShaderSegment(NULL, "(mid-scene)", "-", FrameProfiler::Seg_MidScene);
			FrameProfiler::Scope MidSceneScope(FrameProfiler::Buck_HookMidScene);
			{
				FrameProfiler::Scope ResolveScope(FrameProfiler::Buck_MidResolve);
				TheRenderManager->ResolvePreWaterDepthBuffer();
			}
			TheShaderManager->RenderShadowsMidScene();
			TheShaderManager->PreWaterDepthBufferFilled = true;
		}

		if (FrameProfiler::ShaderDetail) {
			unsigned int Flags = (VertexShader->isSkin ? FrameProfiler::Seg_Actor : 0) | (VertexShader->isTree ? FrameProfiler::Seg_Tree : 0) |
				(VertexShader->isGrass ? FrameProfiler::Seg_Grass : 0) | (PixelShader->isNearWater ? FrameProfiler::Seg_NearWater : 0) |
				(Bark || PixelShader->ShaderProg ? FrameProfiler::Seg_OurPS : 0) | (VertexShader->ShaderProg ? FrameProfiler::Seg_OurVS : 0);
			FrameProfiler::GpuShaderSegment(Bark ? (const void*)Bark : PixelShader, Bark ? Bark->Name : PixelShader->ShaderName, VertexShader->ShaderName, Flags);
		}

		if (RenderManager::CurrentPass == RenderManager::PassNear && !ShellNearWaterPrepDone && PixelShader->isNearWater) {
			ShellNearWaterPrepDone = true;
			ApplyShellShadows("first near water");
			PrepareShellNearWater();
		}

		ShaderRecord* PixelProg = Bark ? Bark->Prog : PixelShader->ShaderProg;
		if (PixelProg && TheRenderManager->renderState->GetPixelShader() != (Bark ? Bark->Handle : PixelShader->ShaderHandle)) PixelProg->SetCT();

		if (RenderManager::CurrentPass == RenderManager::PassNear) BindShellWaterPreWaterDepth(PixelShader);

		if (RenderWindowRootNode) {
			char Name[256];
			NiNode* Node = (NiNode*)MemoryAlloc(sizeof(NiNode)); Node->New(2);			
			sprintf(Name, "Pass %s (%s %s)", Geometry->m_pcName, VertexShader->ShaderName, PixelShader->ShaderName);
			if (!VertexShader->ShaderProg) strcat(Name, " - Vertex: vanilla");
			if (!PixelShader->ShaderProg) strcat(Name, " - Pixel: vanilla");
			if ((!VertexShader->ShaderProg && PixelShader->ShaderProg) || (VertexShader->ShaderProg && !PixelShader->ShaderProg)) {
				strcat(Name, "----------------------------SHADER MISMATCH HERE");
			}
			Node->SetName(Name);
			Node->m_children.Add((NiAVObject**)&Geometry->m_parent); // We do not use the AddObject to avoid to alter the original object
			Node->m_children.Add((NiAVObject**)&Geometry); // Same as above
			RenderWindowRootNode->AddObject(Node, 1);
		}
		if (TheSettingManager->SettingsMain.Develop.LogShaders && TheKeyboardManager->OnKeyPressed(TheSettingManager->SettingsMain.Develop.LogShaders)) {
			Logger::Log("Pass %s (%s %s)", Geometry->m_pcName, VertexShader->ShaderName, PixelShader->ShaderName);
		}
	}
	else {
		if (!MenuManager->IsActive(Menu::MenuType::kMenuType_BigFour) && TheShaderManager->LocationState == CellLocation::Exterior) {
			RenderState->SetRenderState(D3DRS_ZWRITEENABLE, FALSE, 0);
		}
	}

	int CensusSlot = FrameProfiler::Active && FrameProfiler::DrawCensus ? DrawStats::Record(this, Geometry, SkinInstance, PropertyState, Pass, VertexShader, PixelShader) : -1;
	UInt32 result;
	{
		FrameProfiler::Scope EngineScope(FrameProfiler::Buck_HookEngine);
		LONGLONG EngineStart = CensusSlot >= 0 ? FrameProfiler::QpcNow() : 0;
		// The engine binds the pass's handle inside this call; other objects share the shader, so put it back.
		IDirect3DPixelShader9* StockHandle = Bark ? PixelShader->ShaderHandle : NULL;
		if (Bark) PixelShader->ShaderHandle = Bark->Handle;
		result = (this->*SetupShaderPrograms)(Geometry, SkinInstance, SkinPartition, GeometryBufferData, PropertyState, EffectState, WorldTransform, WorldBound);
		if (Bark) PixelShader->ShaderHandle = StockHandle;
		if (CensusSlot >= 0) DrawStats::AddEngineTicks(CensusSlot, FrameProfiler::QpcNow() - EngineStart);
	}
	if (DrawingShadowedBlends) ApplyShadowedBlendAlphaTest(PropertyState);
	if (PixelShader && PixelShader->isWaterSurface && WorldTransform && !*kIsRenderingReflectionPass &&
		(TheShaderManager->InMainScenePass || RenderManager::CurrentPass == RenderManager::PassNear))
		WaterReflectionPlane::OnWaterDraw(WorldTransform->pos.z);

	return result;
}

HRESULT (__thiscall RenderHook::* SetSamplerState)(UInt32, D3DSAMPLERSTATETYPE, UInt32, UInt8);
HRESULT (__thiscall RenderHook::* TrackSetSamplerState)(UInt32, D3DSAMPLERSTATETYPE, UInt32, UInt8);
HRESULT RenderHook::TrackSetSamplerState(UInt32 Sampler, D3DSAMPLERSTATETYPE Type, UInt32 Value, UInt8 Save) {

	if (TheSettingManager->SettingsMain.Main.AnisotropicFilter >= 2) {
		if (Type == D3DSAMP_MAGFILTER) {
			if (Value != D3DTEXF_NONE && Value != D3DTEXF_POINT) Value = D3DTEXF_LINEAR;
		}
		if (Type == D3DSAMP_MINFILTER) {
			if (Value != D3DTEXF_NONE && Value != D3DTEXF_POINT) Value = D3DTEXF_ANISOTROPIC;
		}
		if ((Type == D3DSAMP_MIPFILTER) && ((Value == D3DTEXF_POINT) || (Value == D3DTEXF_LINEAR))) {
			Value = D3DTEXF_LINEAR;
		}
	}
	return (this->*SetSamplerState)(Sampler, Type, Value, Save);

}

NiPixelData* (__cdecl * SaveGameScreenshot)(int*, int*) = (NiPixelData* (__cdecl *)(int*, int*))0x00411B70;
NiPixelData* __cdecl TrackSaveGameScreenshot(int* pWidth, int* pHeight) {

	NiPixelData* r = NULL;

	// Hold the visible frame across the screenshot render, which rasterises into
	// this buffer. Best-effort: without the backup the save just flashes.
	bool Restore = false;
	if (SceneHdrSurface) {
		D3DSURFACE_DESC Desc;
		if (SceneHdrSurface->GetDesc(&Desc) == D3D_OK) {
			if (SceneHdrBackup && (Desc.Width != SceneHdrBackupDesc.Width || Desc.Height != SceneHdrBackupDesc.Height || Desc.Format != SceneHdrBackupDesc.Format)) {
				SceneHdrBackup->Release();
				SceneHdrBackup = NULL;
			}
			if (!SceneHdrBackup && SUCCEEDED(TheRenderManager->device->CreateRenderTarget(Desc.Width, Desc.Height, Desc.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &SceneHdrBackup, NULL)))
				SceneHdrBackupDesc = Desc;
			if (SceneHdrBackup)
				Restore = SUCCEEDED(TheRenderManager->device->StretchRect(SceneHdrSurface, NULL, SceneHdrBackup, NULL, D3DTEXF_NONE));
		}
	}

	TheRenderManager->IsSaveGameScreenShot = 1;
	r = SaveGameScreenshot(pWidth, pHeight);
	TheRenderManager->IsSaveGameScreenShot = 0;

	if (Restore) TheRenderManager->device->StretchRect(SceneHdrBackup, NULL, SceneHdrSurface, NULL, D3DTEXF_NONE);

	return r;

}

void (__cdecl * SetShaderPackage)(int, int, UInt8, int, char*, int) = (void (__cdecl *)(int, int, UInt8, int, char*, int))0x007B45F0;
void __cdecl TrackSetShaderPackage(int Arg1, int Arg2, UInt8 Force1XShaders, int Arg4, char* GraphicsName, int Arg6) {
	
	UInt32* ShaderPackage = (UInt32*)0x00B42F48;
	UInt32* ShaderPackageMax = (UInt32*)0x00B42D74;

	SetShaderPackage(Arg1, Arg2, Force1XShaders, Arg4, GraphicsName, Arg6);
	
	*ShaderPackage = 7;
	*ShaderPackageMax = 7;

}

void (__cdecl * RenderObject)(NiCamera*, NiNode*, NiCullingProcess*, NiVisibleArray*) = (void (__cdecl *)(NiCamera*, NiNode*, NiCullingProcess*, NiVisibleArray*))0x0070C0B0;
void __cdecl TrackRenderObject(NiCamera* Camera, NiNode* Object, NiCullingProcess* CullingProcess, NiVisibleArray* VisibleArray) {

	// The camera and reflection-flag checks reject off-screen renders of the same
	// root (the water function at 0x4D040B/0x4D04A8 passes its own camera).
	bool MainScenePass = (Object == WorldSceneGraph) && (Camera == WorldSceneGraph->camera) && !*kIsRenderingWaterReflections;
	if (MainScenePass) {
		TheShaderManager->InMainScenePass = true;
		TheShaderManager->PreWaterDepthBufferFilled = false;
		TheShaderManager->SortedAlphaReached = false;
		TheShaderManager->AOMidSceneApplied = false;
		TheShaderManager->ClearPOMDepth();
		if (ActorDrawCapture) FinishActorDrawCapture();
		if (TheSettingManager->SettingsMain.Develop.LogShaders && TheKeyboardManager->OnKeyDown(TheSettingManager->SettingsMain.Develop.LogShaders)) { // [GrassOrderDbg]
			ArmActorDrawCapture();
			GrassOrderCapture = true;
			GrassOrderSeq = GrassOrderGrassTraces = GrassOrderWaterTraces = 0;
			Logger::Log("[GrassOrderDbg] ==== capture start (WorldSceneGraph render) ====");
		}
	}
	if (MainScenePass && RenderManager::ShellActive) {
		ShellDrawLogCount = FarWaterLogCount = 0;
		RenderManager::ApplyPass(RenderManager::PassFar);
	}
	if (MainScenePass) FrameProfiler::GpuBegin(FrameProfiler::Gpu_MainPass);
	if (MainScenePass) {
		BeginOcclusionCull();
		WaterReflectionPlane::BeginFrame();
		{
			FrameProfiler::Scope FarScope(FrameProfiler::Buck_PassFar);
			RenderObject(Camera, Object, CullingProcess, VisibleArray);
			WaterReflectionPlane::EndQuery();
		}
		EndOcclusionCull();
	}
	else {
		RenderObject(Camera, Object, CullingProcess, VisibleArray);
		WaterReflectionPlane::EndQuery();
	}
	if (MainScenePass) FrameProfiler::GpuEnd(FrameProfiler::Gpu_MainPass);
	// Clear before the shell renders: this disarms the mid-scene shadow trigger and
	// SetCT's depth resolve for the rest of the frame (shell, first-person and
	// reflection renders). Unlike the latches, BeginScene does not reset it.
	if (MainScenePass) TheShaderManager->InMainScenePass = false;
	if (MainScenePass) TheShaderManager->BindPOMDepth(false);
	if (Object == WorldSceneGraph && GrassOrderCapture) { // [GrassOrderDbg]
		GrassOrderCapture = false;
		Logger::Log("[GrassOrderDbg] ==== capture end (%d passes) ====", GrassOrderSeq);
	}
	if (MainScenePass) {
		if (!TheShaderManager->PreWaterDepthBufferFilled) {
			// Neither a near-water draw nor the sorted lists (RenderBeforeSortedAlpha) fired
			// the apply: resolve the receiver depth and apply shadows now.
			TheRenderManager->ResolvePreWaterDepthBuffer();
			TheShaderManager->RenderShadowsMidScene();
			TheShaderManager->PreWaterDepthBufferFilled = true;
		}
		// Resolve the far pass's depth before the shell clears it, so post-processing
		// sees only [M, F]. SetCT cannot resolve over it later: InMainScenePass is
		// already cleared.
		TheRenderManager->ResolveDepthBuffer();
		// Does nothing if the sorted lists already issued them. Must precede the shell's depth clear.
		IssueOcclusionQueries();

		if (RenderManager::ShellActive) {
			UInt8 Debug = TheSettingManager->SettingsMain.Develop.NearShellDebug;

			// NearShellDebug 2 skips the shell, leaving a hole that shows what it holds.
			if (Debug != 2) {
				// Armed here, not at far-pass entry, so it only arms for a shell that runs.
				ShellNearWaterPrepDone = ShellShadowsApplied = false;
				RenderManager::ApplyPass(RenderManager::PassNear);
				// Clear to the shell's depth just past M: it ends the shell there, and z == w sky
				// shaders fail LESSEQUAL instead of painting over the far pass.
				// The engine's Clear() cannot set the value, hence the device call.
				TheRenderManager->device->Clear(0, NULL, D3DCLEAR_ZBUFFER, 0, RenderManager::ShellDepth.ClearDepth, 0);
				FrameProfiler::GpuBegin(FrameProfiler::Gpu_Shell);
				{
					FrameProfiler::Scope ShellScope(FrameProfiler::Buck_PassShell);
					RenderObject(Camera, Object, CullingProcess, VisibleArray);
					WaterReflectionPlane::EndQuery();
				}
				TheShaderManager->BindPOMDepth(false);
				ApplyShellShadows("end of the shell");
				FrameProfiler::GpuEnd(FrameProfiler::Gpu_Shell);
				RestoreShellWaterDepthSamplers();
				// Flatten only after the last shell draw, since shell water reads the untouched
				// far-pass depth, and before the image-space effects that sample it.
				TheShaderManager->FlattenShellDepth();
			}

			RenderManager::ApplyPass(RenderManager::PassFull);

			if (Debug) {
				Logger::Log("[NearShell] n=%.4f M=%.3f shellFar=%.4f F=%.1f shellDraws=%d skipShell=%d",
					RenderManager::RealNear, RenderManager::ShellBoundary, RenderManager::ShellDepth.Far, RenderManager::RealFar,
					RenderManager::ShellDraws, Debug == 2 ? 1 : 0);
			}
		}
	}
	else if (Object == Player->firstPersonNiNode) {
		// With the shell active, depth was already resolved and then cleared, so a
		// resolve here would replace the far-pass depth with the near-blank shell.
		if (!RenderManager::ShellActive) TheRenderManager->ResolveDepthBuffer();
		TheRenderManager->Clear(NULL, NiRenderer::kClear_ZBUFFER);
		FrameProfiler::GpuScope FirstPersonGpu(FrameProfiler::Gpu_FirstPerson);
		RenderObject(Camera, Object, CullingProcess, VisibleArray);
		WaterReflectionPlane::EndQuery();
	}

}

#elif defined(SKYRIM)
void (__thiscall RenderHook::* Render)(BSRenderedTexture*, int, int);
void (__thiscall RenderHook::* TrackRender)(BSRenderedTexture*, int, int);
void RenderHook::TrackRender(BSRenderedTexture* RenderedTexture, int Arg2, int Arg3) {
	
	TheRenderManager->SetSceneGraph();
	TheShaderManager->UpdateConstants();
	if (TheSettingManager->SettingsMain.Develop.TraceShaders) Logger::Log("RENDERING...");
	(this->*Render)(RenderedTexture, Arg2, Arg3);

}

bool (__thiscall RenderHook::* SetupRenderingPass)(UInt32, UInt32);
bool (__thiscall RenderHook::* TrackSetupRenderingPass)(UInt32, UInt32);
bool RenderHook::TrackSetupRenderingPass(UInt32 Arg1, UInt32 Arg2) {

	bool r = (this->*SetupRenderingPass)(Arg1, Arg2);
	NiD3DVertexShaderEx* VertexShader = *(NiD3DVertexShaderEx**)0x01BABFB4;
	NiD3DPixelShaderEx* PixelShader = *(NiD3DPixelShaderEx**)0x01BABFB0;
	
	if (VertexShader) {
		if (VertexShader->ShaderProg) VertexShader->ShaderProg->SetCT();
		if (TheSettingManager->SettingsMain.Develop.TraceShaders) Logger::Log("SetVertexShader: %s", VertexShader->ShaderName);
	}
	if (PixelShader) {
		if (PixelShader->ShaderProg) PixelShader->ShaderProg->SetCT();
		if (TheSettingManager->SettingsMain.Develop.TraceShaders) Logger::Log("SetPixelShader: %s", PixelShader->ShaderName);
	}
	return r;

}

void (__thiscall RenderHook::* RenderWorldSceneGraph)(Sun*, UInt8, UInt8);
void (__thiscall RenderHook::* TrackRenderWorldSceneGraph)(Sun*, UInt8, UInt8);
void RenderHook::TrackRenderWorldSceneGraph(Sun* SkySun, UInt8 IsFirstPerson, UInt8 WireFrame) {

	(this->*RenderWorldSceneGraph)(SkySun, IsFirstPerson, WireFrame);
	if (!IsFirstPerson) TheRenderManager->ResolveDepthBuffer();

}

static const UInt32 NiDX9RendererClear = 0x00CD5D00;
static __declspec(naked) void ClearDepth()
{
	__asm
	{
		push	ClearMode
		push	0
		call	NiDX9RendererClear
		jmp		kClearDepthReturn
	}
}

static const UInt32 RenderFirstPersonShadow = 0x00695740;
static __declspec(naked) void RenderFirstPersonNode()
{
	__asm
	{
		cmp		ClearMode, 0
		jnz		loc_jumpout
		mov		ClearMode, 4
		pushad
		mov		ecx, TheRenderManager
		call	RenderManager::ResolveDepthBuffer
		popad
		jmp		kRenderFirstPersonNodeRepeat

	loc_jumpout:
		call	RenderFirstPersonShadow
		mov		ClearMode, 0
		jmp		kRenderFirstPersonNodeReturn
	}
}

void SetShadowDistanceValue(float* Distance, UInt32 Pass) {

	if (Pass == 0) *Distance /= TheSettingManager->SettingsMain.ShadowMode.NearQuality;

}

static __declspec(naked) void SetShadowDistance()
{
	__asm
	{
		faddp   st(1), st
		fstp	dword ptr [esp + 0x4C]
		lea		ecx, [esp + 0x4C]
		mov		edx, [esp + 0x74]
		pushad
		pushfd
		push	edx
		push	ecx
		call	SetShadowDistanceValue
		add		esp, 8
		popfd
		popad
		jmp		kSetShadowDistanceReturn
	}
}

static __declspec(naked) void SetShadowDistanceShader()
{
	__asm
	{
		lea		ecx, [esp + 0xE0 - 0xC4 + 4]
		pushad
		pushfd
		push	0
		push	ecx
		call	SetShadowDistanceValue
		add		esp, 8
		popfd
		popad
		mov		ecx, [esp + 0xE0 - 0xC4 + 4]
		mov		[esp + esi * 4 + 0xE0 - 0x98], ecx
		jmp		kSetShadowDistanceShaderReturn
	}
}

static __declspec(naked) void FixSunFlags()
{
	static int max = 0;

	__asm
	{
		or		eax, 0x4002
		add		eax, 0x2B
		push	eax
		mov		eax, [esp + 0x90 - 0x74]
		mov		max, eax
		mov		eax, 0x1BA7680
		mov		eax, [eax]
		mov		eax, [eax + 0x138]
		cmp		max, eax
		je		loc_fix
		jmp		kFixSunFlagsReturn

	loc_fix:
		pop		eax
		mov		eax, 0x0040402D
		push	eax
		jmp		kFixSunFlagsReturn
	}
}

#endif

void (__cdecl * ProcessImageSpaceShaders)(NiDX9Renderer*, BSRenderedTexture*, BSRenderedTexture*) = (void (__cdecl *)(NiDX9Renderer*, BSRenderedTexture*, BSRenderedTexture*))kProcessImageSpaceShaders;
void __cdecl TrackProcessImageSpaceShaders(NiDX9Renderer* Renderer, BSRenderedTexture* RenderedTexture1, BSRenderedTexture* RenderedTexture2) {
	
	BSRenderedTexture* MenuRenderedTexture = *(BSRenderedTexture**)kMenuRenderedTexture;

	if (TheRenderManager->BackBuffer) TheRenderManager->defaultRTGroup->RenderTargets[0]->data->Surface = TheRenderManager->BackBuffer;
	if ((!RenderedTexture2 || MenuRenderedTexture) && TheRenderManager->currentRTGroup) {
		IDirect3DDevice9* Device = TheRenderManager->device;
		if (TheSettingManager->SettingsMain.Main.RenderEffectsBeforeTonemap) {
			TheShaderManager->RenderEffectsBeforeTonemap(RenderedTexture1->RenderedTexture->buffer->data->Surface);
			ProcessImageSpaceShaders(Renderer, RenderedTexture1, RenderedTexture2);
		}
		else {
			ProcessImageSpaceShaders(Renderer, RenderedTexture1, RenderedTexture2);
			TheShaderManager->RenderEffectsAfterTonemap(TheRenderManager->currentRTGroup->RenderTargets[0]->data->Surface);
		}
	}
	else if (TheRenderManager->IsSaveGameScreenShot) {
		// The engine's image-space chain writes the save thumbnail, so run it; OR's
		// effect chain is built for full-resolution buffers and stays out.
		ProcessImageSpaceShaders(Renderer, RenderedTexture1, RenderedTexture2);
	}

	if (TheRenderManager->IsSaveGameScreenShot) {
		if (MenuRenderedTexture)
			TheRenderManager->device->StretchRect(MenuRenderedTexture->RenderTargetGroup->RenderTargets[0]->data->Surface, NULL, TheRenderManager->currentRTGroup->RenderTargets[0]->data->Surface, &TheRenderManager->SaveGameScreenShotRECT, D3DTEXF_NONE);
		else
			TheRenderManager->device->StretchRect(TheRenderManager->defaultRTGroup->RenderTargets[0]->data->Surface, NULL, TheRenderManager->currentRTGroup->RenderTargets[0]->data->Surface, &TheRenderManager->SaveGameScreenShotRECT, D3DTEXF_NONE);
	}

	// Latch the engine's shared scene buffer from normal frames, so a save knows
	// what to preserve.
	if (!RenderedTexture2 && RenderedTexture1 && RenderedTexture1->RenderedTexture && RenderedTexture1->RenderedTexture->buffer)
		SceneHdrSurface = RenderedTexture1->RenderedTexture->buffer->data->Surface;

}

static __declspec(naked) void RenderInterface() {
	
	__asm {
#if defined(NEWVEGAS)
		pushad
		call	RenderMainMenuMovie
		popad
#endif
		call	kRenderInterfaceMethod
		pushad
		mov		ecx, TheGameMenuManager
		call	GameMenuManager::Render
		popad
		jmp		kRenderInterfaceReturn
	}

}

#if defined(OBLIVION)
void DetectorWindowSetNodeName(char* Buffer, char* Format, char* ClassName, char* Name, float LPosX, float LPosY, float LPosZ) {
	
	sprintf(Buffer, "%s", Name);

}
#elif defined(NEWVEGAS)
void DetectorWindowSetNodeName(char* Buffer, int Size, char* Format, char* ClassName, char* Name, float LPosX, float LPosY, float LPosZ) {

	sprintf(Buffer, "%s", Name);

}
#endif

void DetectorWindowCreateTreeView(HWND TreeView) {
	
	HFONT Font = CreateFontA(14, 0, 0, 0, FW_DONTCARE, NULL, NULL, NULL, ANSI_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Consolas");
	SendMessageA(TreeView, WM_SETFONT, (WPARAM)Font, TRUE);
	SendMessageA(TreeView, TVM_SETBKCOLOR, NULL, 0x001E1E1E);
	SendMessageA(TreeView, TVM_SETTEXTCOLOR, NULL, 0x00DCDCDC);

}

static __declspec(naked) void DetectorWindowCreateTreeViewHook() {

	__asm {
		pushad
		push	eax
		call	DetectorWindowCreateTreeView
		pop		eax
		popad
#if defined(OBLIVION)
		pop     edi
		mov		[esi + 0x0C], eax
		pop     esi
		add     esp, 0x40
#elif defined(NEWVEGAS)
		mov     ecx, [ebp - 0x48]
		mov		[ecx + 0x0C], eax
		mov     esp, ebp
		pop     ebp
#endif
		jmp		kDetectorWindowCreateTreeViewReturn
	}

}

void DetectorWindowDumpAttributes(HWND TreeView, UInt32 Msg, WPARAM wParam, LPTVINSERTSTRUCTA lParam) {

	TVITEMEXA Item;
	char T[260] = { '\0' };

	Item.pszText = T;
	Item.mask = TVIF_TEXT;
	Item.hItem = (HTREEITEM)SendMessageA(TreeView, TVM_GETNEXTITEM, TVGN_PARENT, (LPARAM)lParam->hParent);
	Item.cchTextMax = 260;
	SendMessageA(TreeView, TVM_GETITEMA, 0, (LPARAM)&Item);
	if (!memcmp(Item.pszText, "Pass", 4))
		SendMessageA(TreeView, TVM_DELETEITEM, 0, (LPARAM)lParam->hParent);
	else
		if (strlen(Item.pszText)) SendMessageA(TreeView, Msg, wParam, (LPARAM)lParam);

}

static __declspec(naked) void DetectorWindowDumpAttributesHook() {

	__asm {
		call	DetectorWindowDumpAttributes
		add		esp, 16
#if defined(OBLIVION)
		movzx   ecx, word ptr [esi + 0x0A]
#endif
		jmp		kDetectorWindowDumpAttributesReturn
	}

}

void CreateRenderHook() {

	*((int*)&ShowDetectorWindow)			= kShowDetectorWindow;
	TrackShowDetectorWindow					= &RenderHook::TrackShowDetectorWindow;
	*((int*)&Render)						= kRender;
	TrackRender								= &RenderHook::TrackRender;
	*((int*)&BeginScene)					= kBeginScene;
	TrackBeginScene							= &RenderHook::TrackBeginScene;
#if defined(NEWVEGAS)
	*((int*)&RenderWorldSceneGraph)			= 0x00873200;
	TrackRenderWorldSceneGraph				= &RenderHook::TrackRenderWorldSceneGraph;
	*((int*)&RenderFirstPerson)				= 0x00875110;
	TrackRenderFirstPerson					= &RenderHook::TrackRenderFirstPerson;
	*((int*)&GetWaterHeightLOD)				= 0x0045CD80;
	TrackGetWaterHeightLOD					= &RenderHook::TrackGetWaterHeightLOD;
#elif defined(OBLIVION)
	*((int*)&SetupShaderPrograms)			= 0x0077A1F0;
	TrackSetupShaderPrograms				= &RenderHook::TrackSetupShaderPrograms;
	*((int*)&EndTargetGroup)				= 0x007AAA30;
	TrackEndTargetGroup						= &RenderHook::TrackEndTargetGroup;
	*((int*)&HDRRender)						= 0x007BDFC0;
	TrackHDRRender							= &RenderHook::TrackHDRRender;
	*((int*)&FarPlane)						= 0x00410EE0;
	TrackFarPlane							= &RenderHook::TrackFarPlane;
	*((int*)&WaterReflectionCull)			= 0x0049CBF0;
	TrackWaterReflectionCull				= &RenderHook::TrackWaterReflectionCull;
	*((int*)&ReflectionPass)				= 0x0049BEF0;
	TrackReflectionPass						= &RenderHook::TrackReflectionPass;
	*((int*)&SetSamplerState)				= 0x0077B610;
	TrackSetSamplerState					= &RenderHook::TrackSetSamplerState;
	*((int*)&SetupGrassInstances)			= kSetupGrassInstances;
	TrackSetupGrassInstancesPtr				= &GrassInstanceHook::TrackSetupGrassInstances;
	*((int*)&RenderSortedList)				= kRenderSortedList;
	TrackRenderSortedListPtr				= &AccumulatorHook::TrackRenderSortedList;
#elif defined(SKYRIM)
	*((int*)&SetupRenderingPass)			= 0x00CC4E80;
	TrackSetupRenderingPass					= &RenderHook::TrackSetupRenderingPass;
	*((int*)&RenderWorldSceneGraph)			= 0x00692290;
	TrackRenderWorldSceneGraph				= &RenderHook::TrackRenderWorldSceneGraph;
#endif

    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
	DetourAttach(&(PVOID&)ShowDetectorWindow,			*((PVOID*)&TrackShowDetectorWindow));
	DetourAttach(&(PVOID&)Render,						*((PVOID*)&TrackRender));
	DetourAttach(&(PVOID&)BeginScene,					*((PVOID*)&TrackBeginScene));
	DetourAttach(&(PVOID&)ProcessImageSpaceShaders,				  &TrackProcessImageSpaceShaders);
#if defined(NEWVEGAS)
	DetourAttach(&(PVOID&)RenderWorldSceneGraph,		*((PVOID*)&TrackRenderWorldSceneGraph));
	DetourAttach(&(PVOID&)RenderFirstPerson,			*((PVOID*)&TrackRenderFirstPerson));
	DetourAttach(&(PVOID&)GetWaterHeightLOD,			*((PVOID*)&TrackGetWaterHeightLOD));
	DetourAttach(&(PVOID&)SetupRenderingPass,					  &TrackSetupRenderingPass);
	//DetourAttach(&(PVOID&)SetShaderPackage,						  &TrackSetShaderPackage);
#elif defined(OBLIVION)
	DetourAttach(&(PVOID&)SetupShaderPrograms,			*((PVOID*)&TrackSetupShaderPrograms));
	DetourAttach(&(PVOID&)EndTargetGroup,				*((PVOID*)&TrackEndTargetGroup));
	DetourAttach(&(PVOID&)HDRRender,					*((PVOID*)&TrackHDRRender));
	DetourAttach(&(PVOID&)FarPlane,						*((PVOID*)&TrackFarPlane));
	DetourAttach(&(PVOID&)WaterReflectionCull,			*((PVOID*)&TrackWaterReflectionCull));
	DetourAttach(&(PVOID&)ReflectionPass,				*((PVOID*)&TrackReflectionPass));
	DetourAttach(&(PVOID&)SetSamplerState,				*((PVOID*)&TrackSetSamplerState));
	DetourAttach(&(PVOID&)SaveGameScreenshot,					  &TrackSaveGameScreenshot);
	//DetourAttach(&(PVOID&)SetShaderPackage,						  &TrackSetShaderPackage);
	DetourAttach(&(PVOID&)RenderObject,							  &TrackRenderObject);
	DetourAttach(&(PVOID&)SetupGrassInstances,			*((PVOID*)&TrackSetupGrassInstancesPtr));
	DetourAttach(&(PVOID&)RenderSortedList,				*((PVOID*)&TrackRenderSortedListPtr));
#elif defined(SKYRIM)
	DetourAttach(&(PVOID&)SetupRenderingPass,			*((PVOID*)&TrackSetupRenderingPass));
	DetourAttach(&(PVOID&)RenderWorldSceneGraph,		*((PVOID*)&TrackRenderWorldSceneGraph));
#endif
    DetourTransactionCommit();

	WriteRelJump(kRenderInterface,		        (UInt32)RenderInterface);
	WriteRelCall(kDetectorWindowSetNodeName,    (UInt32)DetectorWindowSetNodeName);
	WriteRelJump(kDetectorWindowCreateTreeView, (UInt32)DetectorWindowCreateTreeViewHook);
	WriteRelJump(kDetectorWindowDumpAttributes, (UInt32)DetectorWindowDumpAttributesHook);
	WriteRelJump(kDetectorWindowScale,			kDetectorWindowScaleReturn); // Avoids to add the scale to the node description in the detector window
#if defined(NEWVEGAS)
	WriteRelJump(0x004E4C3B, 0x004E4C42); // Fixes reflections when cell water height is not like worldspace water height
	WriteRelJump(0x004E4DA4, 0x004E4DAC); // Fixes reflections on distant water
	WriteRelCall(kMultiBoundWaterHeightFix1,	(UInt32)MultiBoundWaterHeightFix);
	WriteRelCall(kMultiBoundWaterHeightFix2,	(UInt32)MultiBoundWaterHeightFix);
	if (TheSettingManager->SettingsMain.Main.ReplaceIntro) WriteRelJump(kSetTileShaderConstants, (UInt32)SetTileShaderConstants);
	SafeWrite8(0x008751C0, 0); // Stops to clear the depth buffer when rendering the 1st person node
#elif defined(OBLIVION)
	SafeWrite32(0x0049BFAF, TheSettingManager->SettingsMain.Main.WaterReflectionMapSize); // Constructor
	WriteRelCall(0x0049BFE8, (UInt32)&WaterReflectionPlane::TrackNearWaterCellLookup); // Reflection pass near-water cell lookup
	WriteRelCall(0x0049C75A, (UInt32)&TrackShowDistantStatics); // Reflection pass distant statics of the loaded cells
	SafeWrite32(0x007C1045, TheSettingManager->SettingsMain.Main.WaterReflectionMapSize); // RenderedSurface
	SafeWrite32(0x007C104F, TheSettingManager->SettingsMain.Main.WaterReflectionMapSize); // RenderedSurface
	SafeWrite32(0x007C10F9, TheSettingManager->SettingsMain.Main.WaterReflectionMapSize); // RenderedSurface
	SafeWrite32(0x007C1103, TheSettingManager->SettingsMain.Main.WaterReflectionMapSize); // RenderedSurface
	SafeWrite8(0x00A38280, 0x5A); // Fixes the "purple water bug"
	SafeWrite8(0x0040CE11, 0); // Stops to clear the depth buffer when rendering the 1st person node
	WriteRelJump(0x00553EAC, 0x00553EB2); // Patches the use of Lighting30Shader only for the hair
	//WriteRelJump(0x007D1BC4, 0x007D1BFD); // Patches the use of Lighting30Shader only for the hair
	WriteRelJump(0x007D1BCD, 0x007D1BFD); // Patches the use of Lighting30Shader only for the hair
	if (TheSettingManager->SettingsMain.Main.AnisotropicFilter >= 2) {
		SafeWrite8(0x007BE1D3, TheSettingManager->SettingsMain.Main.AnisotropicFilter);
		SafeWrite8(0x007BE32B, TheSettingManager->SettingsMain.Main.AnisotropicFilter);
	}
	if (TheSettingManager->SettingsMain.Main.RemovePrecipitations) WriteRelJump(0x00543167, 0x00543176);
	*LocalWaterHiRes = 1; // Fixes a bug on the WaterHeightMapConstructor
#elif defined(SKYRIM)
	WriteRelJump(kClearDepth,				(UInt32)ClearDepth);
	WriteRelJump(kRenderFirstPersonNode,	(UInt32)RenderFirstPersonNode);
	if (TheSettingManager->SettingsMain.ShadowMode.NearQuality) {
		WriteRelJump(kSetShadowDistance,		(UInt32)SetShadowDistance);
		WriteRelJump(kSetShadowDistanceShader,	(UInt32)SetShadowDistanceShader);
		if (TheSettingManager->SettingsMain.ShadowMode.MultiPointLighting) {
			WriteRelJump(0x0069A7FF,	0x0069A8A7);
			WriteRelJump(kFixSunFlags,	(UInt32)FixSunFlags);
		}
	}
#endif

}
