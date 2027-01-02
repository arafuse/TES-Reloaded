#pragma once

/// Occlusion culling for the main scene's far pass. Each frame, every cullable reference in view is
/// tested with one occlusion query: its bound, as a screen rect at its nearest depth, against the
/// far pass's depth before any sorted blended surface is drawn. A later far pass skips the references
/// that came back with no pixels by setting AppCulled on their roots for that pass only. It reads the
/// newest pass whose queries have all answered, up to four passes old, because a GPU running behind the
/// CPU leaves the last pass's queries pending; query bounds grow with that age. Hidden objects that come
/// back into view are drawn that many frames late. Oblivion only; inert while [Main] OcclusionCulling is 0.
/// Actors (characters and creatures) follow [Main] OcclusionCullActors: 0 leaves them out, 1 queries
/// and counts them without culling, 2 (default) culls them; their query bound grows by
/// OcclusionActorMargin per frame of latency because they move meanwhile.
/// All functions run on the main thread, from RenderHook's TrackRenderObject.

/// Before the far pass: reads last frame's queries, walks the loaded cells for candidates and sets
/// AppCulled on those that were hidden.
void BeginOcclusionCull();

/// Immediately after the far pass: clears exactly the AppCulled flags BeginOcclusionCull set.
void EndOcclusionCull();

/// Queries every candidate's bound against the far-pass depth, once per far pass; later calls do nothing.
/// Called before the far pass's first sorted blended list: window glass there writes depth, and would
/// hide everything seen through it. Called again after the far pass, before the near shell's depth
/// clear, for a pass that drew no sorted list.
void IssueOcclusionQueries();

/// Drops every pending result and the hidden set, so nothing measured before a load or new game is
/// used. From the co-save load and new-game callbacks.
void ResetOcclusionCull();

/// True between a BeginOcclusionCull that set flags and its EndOcclusionCull.
bool OcclusionCullFlagsHeld();
