#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <unordered_map>
#include <vector>

/// Engine-free clustering for the light merge (LightMerge.cpp): which matching lights form a cluster,
/// how each fades into or out of it, and where the cluster's leader light sits, how far it reaches
/// and how bright it is. Proven by Tools/Tests/LightMergeMathTest.cpp.
namespace LightMergeMath {

	/// Tuning, from the [LightMerge] INI section.
	struct Params {
		float JoinDistance, LeaveDistance, FadeTime, BrightnessExponent, ColorTolerance, RadiusRatio;
	};

	/// Params made safe to cluster with: LeaveDistance below JoinDistance would make a member between
	/// the two flip its target every frame, so Leave is raised to Join. A RadiusRatio below 1 would
	/// match nothing, so it is raised to 1 (equal radii).
	inline Params Sanitize(Params P) {
		if (P.LeaveDistance < P.JoinDistance) P.LeaveDistance = P.JoinDistance;
		if (P.RadiusRatio < 1.0f) P.RadiusRatio = 1.0f;
		return P;
	}

	/// True while a scene break is recent enough that lights still appearing (torches NPCs equip a few
	/// frames after a load) should snap into their groups instead of fading in.
	inline bool IsSnapWindow(double MsSinceBreak, double WindowMs) {
		return MsSinceBreak < WindowMs;
	}

	/// One scene light this frame. Key identifies it across frames; Eligible is false for lights that
	/// must never merge (the player's light, magic lights, non-carried lights).
	struct LightInput {
		const void* Key;
		float       Pos[3];
		float       Color[3];
		float       Radius;
		bool        Eligible;
	};

	enum Role { Role_Solo, Role_Leader, Role_Follower };

	/// What to do with one light this frame. ColorScale multiplies its diffuse color; a leader's Pos
	/// and Radius replace its own; a Hidden follower is fully absorbed and may be removed from the
	/// engine's light assignment. Shift is how much of a leader's Radius comes from the members
	/// standing apart (0 for any other light).
	struct LightOutput {
		const void* Key;
		Role        Role;
		float       Weight;
		float       ColorScale;
		float       Pos[3];
		float       Radius;
		float       Shift;
		bool        Hidden;
		const void* LeaderKey;
	};

	inline float Distance(const float A[3], const float B[3]) {
		float X = A[0] - B[0], Y = A[1] - B[1], Z = A[2] - B[2];
		return std::sqrt(X * X + Y * Y + Z * Z);
	}

	/// True when lights whose radii span Min to Max may share a group. A light without a radius never may.
	inline bool RadiiFit(float Min, float Max, float Ratio) {
		return Min > 0.0f && Max <= Min * Ratio;
	}

	/// True when every color channel of two lights is within the tolerance.
	inline bool SameColor(const LightInput& A, const LightInput& B, const Params& P) {
		for (int i = 0; i < 3; i++)
			if (std::fabs(A.Color[i] - B.Color[i]) > P.ColorTolerance) return false;
		return true;
	}

	/// True when two lights may merge with each other: the same color, and radii within the ratio.
	inline bool Matches(const LightInput& A, const LightInput& B, const Params& P) {
		return SameColor(A, B, P) && RadiiFit(std::fmin(A.Radius, B.Radius), std::fmax(A.Radius, B.Radius), P.RadiusRatio);
	}

	/// A light's share of a group reaching GroupRadius: the ratio of the ground areas they cover, so
	/// a small torch adds little to a lantern. Above 1 for a large light still fading in.
	inline float Contribution(float Radius, float GroupRadius) {
		float Ratio = Radius / GroupRadius;
		return Ratio * Ratio;
	}

	/// The leader's brightness factor: (sum of the members' contributions)^Exponent.
	inline float LeaderScale(float ContributionSum, float Exponent) {
		return std::pow(ContributionSum, Exponent);
	}

	/// True when merge state must start over: the first frame, a different worldspace or interior
	/// (Scene is the worldspace, or the cell when interior), or a gap long enough to be a load. An
	/// exterior cell border is not a break.
	inline bool IsSceneBreak(const void* PrevScene, const void* Scene, double GapMs, double LoadGapMs) {
		return !PrevScene || PrevScene != Scene || GapMs > LoadGapMs;
	}

	/// One merged light's real values, as the actor light level must see them while the render has
	/// the light moved, dimmed or hidden. Source is the engine light the level code excludes by.
	struct TrueLight {
		const void* Key;
		const void* Source;
		float       Pos[3];
		float       Radius;
		float       MaxDiffuse;
		bool        Hidden;
		bool        PlanesActive;    // SSL +0x14C: the light is clipped by planes instead of its radius
		unsigned    PlaneMask;       // SSL +0x1B0: which of the six planes are tested
		float       Planes[6][4];    // SSL +0x150: normal xyz, constant
	};

	/// The engine's "light reaches object" test (0x7D2EA0) on a bounding sphere. With planes, the
	/// sphere is out when it lies wholly behind any tested plane (n.c - k <= -r); otherwise it is in
	/// when the light's radius exceeds the distance to the sphere's surface.
	inline bool ReachesSphere(const TrueLight& L, const float Center[3], float Radius) {
		if (!L.PlanesActive) return L.Radius > Distance(L.Pos, Center) - Radius;
		for (int i = 0; i < 6; i++) {
			if (!(L.PlaneMask & (1u << i))) continue;
			const float* N = L.Planes[i];
			if (N[0] * Center[0] + N[1] * Center[1] + N[2] * Center[2] - N[3] <= -Radius) return false;
		}
		return true;
	}

	/// The engine's light-level share (0x7D31B0): (1 - clamp(d/r)^2) * max diffuse; 0 for the
	/// excluded light (the actor's own).
	inline float LightLevelShare(const TrueLight& L, const float At[3], const void* Exclude) {
		if (L.Source == Exclude || L.Radius <= 0.0f) return 0.0f;
		float T = Distance(L.Pos, At) / L.Radius;
		if (T > 1.0f) T = 1.0f;
		return (1.0f - T * T) * L.MaxDiffuse;
	}

	/// Double-buffered table of TrueLights: one writer (the main thread, once a frame) and readers on
	/// any thread. A View taken before a Publish stays intact through the next one.
	class TrueLightTable {
	public:
		static const int Capacity = 64;

		struct View {
			const TrueLight* Lights;
			int              Count;
			const TrueLight* Find(const void* Key) const {
				for (int i = 0; i < Count; i++)
					if (Lights[i].Key == Key) return &Lights[i];
				return nullptr;
			}
		};

		/// The buffer readers are not using; fill up to Capacity entries, then Publish.
		TrueLight* BeginWrite() { return Buffers[1 - Front.load(std::memory_order_acquire)]; }

		void Publish(int Count) {
			int Back = 1 - Front.load(std::memory_order_relaxed);
			Counts[Back] = Count < Capacity ? Count : Capacity;
			Front.store(Back, std::memory_order_release);
		}

		View Read() const {
			int F = Front.load(std::memory_order_acquire);
			View V = { Buffers[F], Counts[F] };
			return V;
		}

	private:
		TrueLight        Buffers[2][Capacity] = {};
		int              Counts[2] = { 0, 0 };
		std::atomic<int> Front{ 0 };
	};

	/// Keeps clusters stable across frames: hysteresis between JoinDistance and LeaveDistance, fade
	/// weights stepped by elapsed time, and a leader kept for the cluster's whole life.
	class Clusterer {
	public:
		void Reset() { Clusters.clear(); Outputs_.clear(); }

		/// Snap = true sets every weight to its target (load, cell change, FadeTime <= 0). A light
		/// without a radius counts as gone, since the group values divide by it.
		void Update(const LightInput* Lights, int Count, const Params& P, float DeltaSeconds, bool Snap) {
			Index.clear();
			Assigned.assign(Count, 0);
			for (int i = 0; i < Count; i++) {
				if (Lights[i].Radius > 0.0f) Index[Lights[i].Key] = i;
				else Assigned[i] = 1;
			}

			UpdateExistingClusters(Lights, P);
			JoinExistingClusters(Lights, Count, P);
			FormNewClusters(Lights, Count, P);
			StepWeights(P, DeltaSeconds, Snap);
			WriteOutputs(Lights, Count, P);
		}

		/// One per input of the last Update, same order.
		const std::vector<LightOutput>& Outputs() const { return Outputs_; }

	private:
		struct Member { const void* Key; float Weight; float Target; };
		struct Cluster {
			const void*         Leader;
			std::vector<Member> Followers;
			float               Centroid[3];
			bool                Dissolving;
		};

		std::vector<Cluster>                  Clusters;
		std::vector<LightOutput>              Outputs_;
		std::unordered_map<const void*, int>  Index;
		std::vector<char>                     Assigned;

		int Find(const void* Key) const {
			auto It = Index.find(Key);
			return It == Index.end() ? -1 : It->second;
		}

		/// True when the candidate's radius fits every member that is not fading out, not just the leader.
		bool FitsGroup(const Cluster& C, const LightInput* Lights, const LightInput& Candidate, const Params& P) const {
			float LeaderRadius = Lights[Find(C.Leader)].Radius;
			float Min = std::fmin(Candidate.Radius, LeaderRadius), Max = std::fmax(Candidate.Radius, LeaderRadius);
			for (const Member& M : C.Followers) {
				if (M.Target <= 0.0f) continue;
				float Radius = Lights[Find(M.Key)].Radius;
				Min = std::fmin(Min, Radius);
				Max = std::fmax(Max, Radius);
			}
			return RadiiFit(Min, Max, P.RadiusRatio);
		}

		void UpdateExistingClusters(const LightInput* Lights, const Params& P) {
			for (size_t c = 0; c < Clusters.size(); ) {
				Cluster& C = Clusters[c];
				for (size_t f = 0; f < C.Followers.size(); ) {
					if (Find(C.Followers[f].Key) < 0) C.Followers.erase(C.Followers.begin() + f);
					else f++;
				}
				int Leader = Find(C.Leader);
				if ((Leader < 0 || !Lights[Leader].Eligible) && !PromoteFollower(C, Lights)) {
					Clusters.erase(Clusters.begin() + c);
					continue;
				}
				Leader = Find(C.Leader);
				Assigned[Leader] = 1;
				if (C.Followers.empty()) {
					Clusters.erase(Clusters.begin() + c);
					continue;
				}
				if (!C.Dissolving) C.Dissolving = LeaderLeft(C, Lights[Leader], P);
				for (Member& M : C.Followers) {
					int i = Find(M.Key);
					Assigned[i] = 1;
					const LightInput& L = Lights[i];
					bool Valid = L.Eligible && Matches(Lights[Leader], L, P);
					float Dist = Distance(L.Pos, C.Centroid);
					if (C.Dissolving || !Valid) M.Target = 0.0f;
					else if (M.Target > 0.0f) M.Target = Dist <= P.LeaveDistance ? 1.0f : 0.0f;
					else M.Target = Dist <= P.JoinDistance && FitsGroup(C, Lights, L, P) ? 1.0f : 0.0f;
				}
				c++;
			}
		}

		/// The leader's light is gone or ineligible: the most absorbed eligible follower (nearest the
		/// centre on a tie) leads instead, so the others stay merged and the group's brightness does not
		/// jump. False when no follower is left to lead.
		bool PromoteFollower(Cluster& C, const LightInput* Lights) {
			int Best = -1;
			float BestDist = 0.0f;
			for (size_t f = 0; f < C.Followers.size(); f++) {
				const LightInput& L = Lights[Find(C.Followers[f].Key)];
				if (!L.Eligible) continue;
				float Dist = Distance(L.Pos, C.Centroid);
				float W = C.Followers[f].Weight, BestW = Best < 0 ? -1.0f : C.Followers[Best].Weight;
				if (W > BestW || (W == BestW && Dist < BestDist)) { Best = (int)f; BestDist = Dist; }
			}
			if (Best < 0) return false;
			C.Leader = C.Followers[Best].Key;
			C.Followers.erase(C.Followers.begin() + Best);
			return !C.Followers.empty();
		}

		/// The leader has walked beyond LeaveDistance of the cluster's last centre (the same test a
		/// follower leaves by, so a two-light cluster behaves the same whichever light walks off).
		static bool LeaderLeft(const Cluster& C, const LightInput& Leader, const Params& P) {
			return Distance(Leader.Pos, C.Centroid) > P.LeaveDistance;
		}

		void JoinExistingClusters(const LightInput* Lights, int Count, const Params& P) {
			for (int i = 0; i < Count; i++) {
				if (Assigned[i] || !Lights[i].Eligible) continue;
				Cluster* Best = nullptr;
				float BestDist = P.JoinDistance;
				for (Cluster& C : Clusters) {
					if (C.Dissolving || !SameColor(Lights[Find(C.Leader)], Lights[i], P) || !FitsGroup(C, Lights, Lights[i], P)) continue;
					float Dist = Distance(Lights[i].Pos, C.Centroid);
					if (Dist <= BestDist) { BestDist = Dist; Best = &C; }
				}
				if (!Best) continue;
				Best->Followers.push_back({ Lights[i].Key, 0.0f, 1.0f });
				Assigned[i] = 1;
			}
		}

		void FormNewClusters(const LightInput* Lights, int Count, const Params& P) {
			std::vector<int> Group;
			for (int i = 0; i < Count; i++) {
				if (Assigned[i] || !Lights[i].Eligible) continue;
				Group.assign(1, i);
				float Min = Lights[i].Radius, Max = Lights[i].Radius;
				for (int j = 0; j < Count; j++) {
					if (j == i || Assigned[j] || !Lights[j].Eligible || !SameColor(Lights[i], Lights[j], P)) continue;
					if (Distance(Lights[i].Pos, Lights[j].Pos) > P.JoinDistance) continue;
					float NewMin = std::fmin(Min, Lights[j].Radius), NewMax = std::fmax(Max, Lights[j].Radius);
					if (!RadiiFit(NewMin, NewMax, P.RadiusRatio)) continue;
					Min = NewMin;
					Max = NewMax;
					Group.push_back(j);
				}
				if (Group.size() < 2) continue;
				std::sort(Group.begin(), Group.end());
				float Center[3] = { 0.0f, 0.0f, 0.0f };
				float ShareSum = 0.0f;
				for (int g : Group) {
					float Share = Contribution(Lights[g].Radius, Lights[i].Radius);
					for (int k = 0; k < 3; k++) Center[k] += Share * Lights[g].Pos[k];
					ShareSum += Share;
				}
				for (int k = 0; k < 3; k++) Center[k] /= ShareSum;
				int Leader = Group[0];
				float LeaderDist = Distance(Lights[Leader].Pos, Center);
				for (int g : Group) {
					float Dist = Distance(Lights[g].Pos, Center);
					if (Dist < LeaderDist) { LeaderDist = Dist; Leader = g; }
				}
				Cluster C = {};
				C.Leader = Lights[Leader].Key;
				for (int g : Group) {
					Assigned[g] = 1;
					if (g != Leader) C.Followers.push_back({ Lights[g].Key, 0.0f, 1.0f });
				}
				Clusters.push_back(C);
			}
		}

		void StepWeights(const Params& P, float DeltaSeconds, bool Snap) {
			bool Instant = Snap || P.FadeTime <= 0.0f;
			float Step = Instant ? 1.0f : DeltaSeconds / P.FadeTime;
			for (size_t c = 0; c < Clusters.size(); ) {
				std::vector<Member>& F = Clusters[c].Followers;
				for (size_t f = 0; f < F.size(); ) {
					Member& M = F[f];
					if (M.Weight < M.Target) M.Weight = std::fmin(M.Weight + Step, M.Target);
					else if (M.Weight > M.Target) M.Weight = std::fmax(M.Weight - Step, M.Target);
					if (M.Target <= 0.0f && M.Weight <= 0.0f) F.erase(F.begin() + f);
					else f++;
				}
				if (F.empty()) Clusters.erase(Clusters.begin() + c);
				else c++;
			}
		}

		void WriteOutputs(const LightInput* Lights, int Count, const Params& P) {
			Outputs_.resize(Count);
			for (int i = 0; i < Count; i++) {
				LightOutput& O = Outputs_[i];
				O.Key = Lights[i].Key;
				O.Role = Role_Solo;
				O.Weight = 0.0f;
				O.ColorScale = 1.0f;
				for (int k = 0; k < 3; k++) O.Pos[k] = Lights[i].Pos[k];
				O.Radius = Lights[i].Radius;
				O.Shift = 0.0f;
				O.Hidden = false;
				O.LeaderKey = nullptr;
			}
			for (Cluster& C : Clusters) {
				const LightInput& Leader = Lights[Find(C.Leader)];
				float GroupRadius = Leader.Radius;
				for (const Member& M : C.Followers)
					GroupRadius = std::fmax(GroupRadius, Leader.Radius + M.Weight * (Lights[Find(M.Key)].Radius - Leader.Radius));
				float ShareSum = Contribution(Leader.Radius, GroupRadius);
				float Sum[3];
				for (int k = 0; k < 3; k++) Sum[k] = ShareSum * Leader.Pos[k];
				for (const Member& M : C.Followers) {
					const LightInput& L = Lights[Find(M.Key)];
					float Share = M.Weight * Contribution(L.Radius, GroupRadius);
					for (int k = 0; k < 3; k++) Sum[k] += Share * L.Pos[k];
					ShareSum += Share;
				}
				for (int k = 0; k < 3; k++) C.Centroid[k] = Sum[k] / ShareSum;
				float Shift = Distance(Leader.Pos, C.Centroid);
				float Reach = Leader.Radius + Shift;
				for (const Member& M : C.Followers) {
					int i = Find(M.Key);
					float Dist = Distance(Lights[i].Pos, C.Centroid);
					Shift = std::fmax(Shift, M.Weight * Dist);
					Reach = std::fmax(Reach, Leader.Radius + M.Weight * (Lights[i].Radius + Dist - Leader.Radius));
					LightOutput& O = Outputs_[i];
					O.Role = Role_Follower;
					O.Weight = M.Weight;
					O.ColorScale = 1.0f - M.Weight;
					O.Hidden = M.Weight >= 1.0f;
					O.LeaderKey = C.Leader;
				}
				LightOutput& O = Outputs_[Find(C.Leader)];
				O.Role = Role_Leader;
				O.ColorScale = LeaderScale(ShareSum, P.BrightnessExponent);
				for (int k = 0; k < 3; k++) O.Pos[k] = C.Centroid[k];
				O.Radius = Reach;
				O.Shift = Shift;
				O.LeaderKey = C.Leader;
			}
		}
	};

	/// How the radius and color rules shaped one frame's clusters, for the debug log.
	struct MergeCounts {
		int Mixed;         // followers whose radius differs from their leader's by more than a unit
		int ColorSplit;    // solo lights kept out of a neighbour's cluster by color alone
	};

	/// Counts over the inputs of a Clusterer::Update and its Outputs.
	inline MergeCounts CountMerges(const LightInput* Lights, int Count, const std::vector<LightOutput>& Outputs, const Params& P) {
		MergeCounts N = { 0, 0 };
		for (int i = 0; i < Count; i++) {
			const LightInput& L = Lights[i];
			if (Outputs[i].Role == Role_Follower) {
				for (int j = 0; j < Count; j++)
					if (Lights[j].Key == Outputs[i].LeaderKey && std::fabs(Lights[j].Radius - L.Radius) > 1.0f) N.Mixed++;
			}
			if (Outputs[i].Role != Role_Solo || !L.Eligible) continue;
			for (int j = 0; j < Count; j++) {
				const LightInput& Other = Lights[j];
				if (j == i || !Other.Eligible || SameColor(L, Other, P)) continue;
				if (Distance(L.Pos, Other.Pos) > P.JoinDistance) continue;
				if (!RadiiFit(std::fmin(L.Radius, Other.Radius), std::fmax(L.Radius, Other.Radius), P.RadiusRatio)) continue;
				N.ColorSplit++;
				break;
			}
		}
		return N;
	}

}
