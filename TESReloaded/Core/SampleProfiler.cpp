#include "SampleProfiler.h"
#include "Managers.h"

#include <tlhelp32.h>
#include <dbghelp.h>
#include <intrin.h>
#include <map>
#include <vector>
#include <algorithm>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace SampleProfiler {

	volatile bool InRender = false;

	namespace {

		// Bytes of stack copied per sample for the inclusive scan. Deep enough to
		// span the engine's update call chains, shallow enough that the main thread
		// stays suspended for only a couple of microseconds.
		const UInt32 StackScanBytes = 3072;
		const int    MaxModules     = 192;
		const int    MaxCodeRanges  = 512;
		const int    TableBits      = 16;
		const UInt32 TableSize      = 1u << TableBits;
		const UInt32 TableMax       = (TableSize * 7) / 10; // keep linear probing short
		const int    MaxPerSample   = 96;                   // unique return addresses kept per sample
		const int    TopN           = 40;
		const int    TopFunctions   = 60;                   // rows in each per-phase function table
		const int    ChainDepth     = 3;                    // return addresses kept per caller chain
		const int    ChainWords     = ChainDepth + 1;       // the leaf EIP, then the chain, innermost first
		const int    ChainLeaves    = 12;                   // top exclusive sites given a caller breakdown
		const int    ChainsPerLeaf  = 6;
		const int    GameChainsPerLeaf = 10;             // deeper keys split into more distinct rows
		const int    GameChainDepth = 6;                    // game-module return addresses kept per game chain
		const int    GameChainWords = GameChainDepth + 1;

		struct ModuleEntry {
			UInt32 Base;
			UInt32 Size;
			bool   Game;    // Oblivion.exe or this plugin: code we can name and act on
			char   Name[64];
			char   Path[MAX_PATH];
		};
		ModuleEntry gModules[MaxModules];
		int         gModuleCount = 0;

		// Executable sections of every module, in address order. An image with 64 KB section
		// alignment (Special K's driver DLLs) has reserved, uncommitted gaps between sections,
		// so an address inside a module is not necessarily readable; one inside its code is.
		struct CodeRange { UInt32 Start; UInt32 End; };
		CodeRange gCode[MaxCodeRanges];
		int       gCodeCount   = 0;
		UInt32    gCodeDropped = 0;     // executable sections that did not fit gCode
		UInt32    gProbeFaults = 0;     // candidates whose call-byte probe faulted (module unloaded)

		// Fixed-capacity open-addressing histogram. Fixed capacity is the point: the
		// sampler thread must never allocate, because it runs while the main thread
		// may be suspended inside the allocator.
		struct Table {
			UInt32* Key;    // 0 = empty slot; address 0 is never sampled
			UInt32* Count;
			UInt32  Used;
		};
		Table  gExcl[2];                    // [0] update phase, [1] render phase
		Table  gIncl;
		// Per phase, keyed by the START of each game-module function on the stack, counted at most once
		// per sample. Answers "what share of the phase ran under this function" without gIncl's double
		// counting, whose keys are raw return addresses.
		Table  gInclFn[2];
		// Sorted start addresses of every Oblivion.exe and plugin symbol, built from the PDBs in Start()
		// so the sampler can map a return address to its function with a binary search.
		UInt32* gFnStarts = NULL;
		UInt32  gFnCount  = 0;
		// Leaf EIP plus the first return addresses found above it on the stack. For a leaf that keeps
		// nothing on the stack (InterlockedIncrement, most tiny helpers) the first one is [ESP]: exact.
		struct ChainTable {
			UInt32* Key;    // Words per slot; a slot whose leaf word is 0 is empty
			UInt32* Count;
			UInt32  Used;
			int     Words;
		};
		ChainTable gChains;
		// Leaf EIP plus the first return addresses above it that lie in a game module. The plain
		// chain stops inside the driver for a deep system leaf; this one names the engine call
		// that led there. Heuristic: a stale game address left in a driver frame can win.
		ChainTable gGameChains;
		UInt32 gModuleSamples[MaxModules + 1] = {}; // last slot = address outside every known module

		HANDLE        gThread     = NULL;
		HANDLE        gMain       = NULL;
		UInt32        gStackBase  = 0;
		volatile LONG gRunning    = 0;
		LONGLONG      gQpcFreq    = 0;
		LONGLONG      gStartQpc   = 0;
		LONGLONG      gStopQpc    = 0;
		UInt32        gSamples    = 0;
		// Counted by CheckKey, which the render hook calls exactly once per frame.
		// Without it a report cannot be converted from sample shares into ms/frame
		// without someone reading an FPS counter off the screen, and a report that
		// needs an external number to interpret is a report that gets misread.
		volatile LONG gFrames    = 0;
		UInt32        gPhaseCount[2] = { 0, 0 };
		UInt32        gDropped    = 0;      // samples whose keys did not fit the table
		UInt32        gSuspendFail = 0;
		int           gHz         = 1000;

		// --- histogram ---------------------------------------------------------

		bool AllocTable(Table& T) {
			T.Key   = (UInt32*)calloc(TableSize, sizeof(UInt32));
			T.Count = (UInt32*)calloc(TableSize, sizeof(UInt32));
			T.Used  = 0;
			return T.Key && T.Count;
		}

		void FreeTable(Table& T) {
			free(T.Key); free(T.Count);
			T.Key = NULL; T.Count = NULL; T.Used = 0;
		}

		void Bump(Table& T, UInt32 Addr) {
			if (!T.Key) return;
			UInt32 h = (Addr * 2654435761u) >> (32 - TableBits);
			for (;;) {
				UInt32 k = T.Key[h];
				if (k == Addr) { T.Count[h]++; return; }
				if (k == 0) {
					if (T.Used >= TableMax) { gDropped++; return; }
					T.Key[h] = Addr; T.Count[h] = 1; T.Used++;
					return;
				}
				h = (h + 1) & (TableSize - 1);
			}
		}

		bool AllocChains(ChainTable& T, int Words) {
			T.Key   = (UInt32*)calloc(TableSize * Words, sizeof(UInt32));
			T.Count = (UInt32*)calloc(TableSize, sizeof(UInt32));
			T.Used  = 0;
			T.Words = Words;
			return T.Key && T.Count;
		}

		void FreeChains(ChainTable& T) {
			free(T.Key); free(T.Count);
			T.Key = NULL; T.Count = NULL; T.Used = 0;
		}

		void BumpChain(ChainTable& T, const UInt32* Chain) {
			if (!T.Key) return;
			UInt32 h = 0;
			for (int w = 0; w < T.Words; w++) h = (h ^ Chain[w]) * 2654435761u;
			h >>= (32 - TableBits);
			for (;;) {
				UInt32* k = &T.Key[h * T.Words];
				if (!memcmp(k, Chain, T.Words * sizeof(UInt32))) { T.Count[h]++; return; }
				if (k[0] == 0) {
					if (T.Used >= TableMax) { gDropped++; return; }
					memcpy(k, Chain, T.Words * sizeof(UInt32));
					T.Count[h] = 1; T.Used++;
					return;
				}
				h = (h + 1) & (TableSize - 1);
			}
		}

		// --- modules -----------------------------------------------------------

		// Section headers come in ascending address order, so walking modules sorted by base
		// leaves gCode sorted too.
		void AddCodeRanges(UInt32 Base) {
			__try {
				const IMAGE_DOS_HEADER* Dos = (const IMAGE_DOS_HEADER*)Base;
				if (Dos->e_magic != IMAGE_DOS_SIGNATURE) return;
				const IMAGE_NT_HEADERS32* Nt = (const IMAGE_NT_HEADERS32*)(Base + Dos->e_lfanew);
				if (Nt->Signature != IMAGE_NT_SIGNATURE) return;
				const IMAGE_SECTION_HEADER* S = IMAGE_FIRST_SECTION(Nt);
				for (WORD i = 0; i < Nt->FileHeader.NumberOfSections; i++) {
					if (!(S[i].Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
					if (gCodeCount >= MaxCodeRanges) { gCodeDropped++; continue; }
					UInt32 Size = S[i].Misc.VirtualSize ? S[i].Misc.VirtualSize : S[i].SizeOfRawData;
					gCode[gCodeCount++] = CodeRange{ Base + S[i].VirtualAddress, Base + S[i].VirtualAddress + Size };
				}
			}
			__except (EXCEPTION_EXECUTE_HANDLER) {}
		}

		// Sorted by base so the per-candidate lookup is a binary search: the inclusive
		// scan runs this up to MaxPerSample times per sample.
		void BuildModuleTable() {
			gModuleCount = 0;
			HANDLE Snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
			if (Snap == INVALID_HANDLE_VALUE) return;
			HMODULE Plugin = NULL;
			GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				(LPCSTR)&BuildModuleTable, &Plugin);
			UInt32 ExeBase    = (UInt32)GetModuleHandleA(NULL);
			UInt32 PluginBase = (UInt32)Plugin;
			// The W variants, converted down: dbghelp's ANSI entry points need char paths.
			MODULEENTRY32W Me;
			Me.dwSize = sizeof(Me);
			for (BOOL ok = Module32FirstW(Snap, &Me); ok && gModuleCount < MaxModules; ok = Module32NextW(Snap, &Me)) {
				ModuleEntry& E = gModules[gModuleCount++];
				E.Base = (UInt32)Me.modBaseAddr;
				E.Size = (UInt32)Me.modBaseSize;
				E.Game = E.Base == ExeBase || E.Base == PluginBase;
				WideCharToMultiByte(CP_ACP, 0, Me.szModule,  -1, E.Name, sizeof(E.Name), NULL, NULL);
				WideCharToMultiByte(CP_ACP, 0, Me.szExePath, -1, E.Path, sizeof(E.Path), NULL, NULL);
				E.Name[sizeof(E.Name) - 1] = 0;
				E.Path[sizeof(E.Path) - 1] = 0;
			}
			CloseHandle(Snap);

			for (int i = 1; i < gModuleCount; i++) {
				ModuleEntry Tmp = gModules[i];
				int j = i - 1;
				while (j >= 0 && gModules[j].Base > Tmp.Base) { gModules[j + 1] = gModules[j]; j--; }
				gModules[j + 1] = Tmp;
			}

			gCodeCount = 0;
			gCodeDropped = 0;
			for (int i = 0; i < gModuleCount; i++) AddCodeRanges(gModules[i].Base);
		}

		int ModuleOf(UInt32 Addr) {
			int lo = 0, hi = gModuleCount - 1, found = -1;
			while (lo <= hi) {
				int mid = (lo + hi) / 2;
				if (gModules[mid].Base <= Addr) { found = mid; lo = mid + 1; }
				else hi = mid - 1;
			}
			if (found < 0) return -1;
			if (Addr < gModules[found].Base + gModules[found].Size) return found;
			return -1;
		}

		/// True when every byte the call-encoding probe reads, [Ret - 7, Ret), lies in one executable section.
		bool InCode(UInt32 Ret) {
			int lo = 0, hi = gCodeCount - 1, found = -1;
			while (lo <= hi) {
				int mid = (lo + hi) / 2;
				if (gCode[mid].Start <= Ret - 7) { found = mid; lo = mid + 1; }
				else hi = mid - 1;
			}
			return found >= 0 && Ret <= gCode[found].End;
		}

		// A stack dword is treated as a return address when the bytes immediately
		// before it decode as one of x86's call encodings. This is the standard
		// heuristic; see the header for what it can and cannot be trusted to say.
		// A module that unloads after the table was built makes the probe fault: that
		// candidate is dropped and counted, and the rest of the stack is still scanned.
		bool LooksLikeReturnAddress(UInt32 Ret) {
			if (!InCode(Ret)) return false;
			__try {
				const UInt8* p = (const UInt8*)Ret;
				if (p[-5] == 0xE8) return true;                             // call rel32
				if (p[-2] == 0xFF && (p[-1] & 0x38) == 0x10) return true;   // call reg / call [reg]
				if (p[-3] == 0xFF && (p[-2] & 0x38) == 0x10) return true;   // call [reg+disp8]
				if (p[-4] == 0xFF && (p[-3] & 0x38) == 0x10) return true;   // call [reg+idx*s+disp8]
				if (p[-6] == 0xFF && (p[-5] & 0x38) == 0x10) return true;   // call [disp32] / [reg+disp32]
				if (p[-7] == 0xFF && (p[-6] & 0x38) == 0x10) return true;   // call [reg+idx*s+disp32]
			}
			__except (EXCEPTION_EXECUTE_HANDLER) { gProbeFaults++; }
			return false;
		}

		// --- sampling ----------------------------------------------------------

		/// The start of the game-module function holding Addr, or 0 when no symbol precedes it.
		UInt32 FunctionOf(UInt32 Addr) {
			if (!gFnCount || Addr < gFnStarts[0]) return 0;
			UInt32 lo = 0, hi = gFnCount - 1;
			while (lo < hi) {
				UInt32 mid = (lo + hi + 1) / 2;
				if (gFnStarts[mid] <= Addr) lo = mid;
				else hi = mid - 1;
			}
			return gFnStarts[lo];
		}

		/// Counts Addr's function once per sample in the phase's function table.
		void BumpFunction(int Ph, UInt32 Addr, UInt32* Fns, int& FnCount) {
			UInt32 Fn = FunctionOf(Addr);
			if (!Fn || FnCount >= MaxPerSample) return;
			for (int i = 0; i < FnCount; i++) if (Fns[i] == Fn) return;
			Fns[FnCount++] = Fn;
			Bump(gInclFn[Ph], Fn);
		}

		int ScanStack(const UInt32* Words, UInt32 WordCount, UInt32* Seen, int SeenCount, int Ph, UInt32* Fns, int& FnCount) {
			for (UInt32 i = 0; i < WordCount && SeenCount < MaxPerSample; i++) {
				UInt32 v = Words[i];
				if (v < 0x10000) continue;
				int m = ModuleOf(v);
				if (m < 0 || !LooksLikeReturnAddress(v)) continue;
				int d = 0;
				for (; d < SeenCount; d++) if (Seen[d] == v) break;
				if (d < SeenCount) continue;
				Seen[SeenCount++] = v;
				Bump(gIncl, v);
				if (gModules[m].Game) BumpFunction(Ph, v, Fns, FnCount);
			}
			return SeenCount;
		}

		void TakeSample(UInt8* StackBuf) {
			CONTEXT Ctx;
			memset(&Ctx, 0, sizeof(Ctx));
			Ctx.ContextFlags = CONTEXT_CONTROL;

			UInt32 Eip = 0, Esp = 0, Copied = 0;
			bool   Phase = false;

			// Lock- and allocation-free until Resume: the stopped thread may hold the heap
			// or loader lock. Hence no VirtualQuery; the stack ceiling is cached up front.
			if (SuspendThread(gMain) == (DWORD)-1) { gSuspendFail++; return; }
			Phase = InRender;
			if (GetThreadContext(gMain, &Ctx)) {
				Eip = Ctx.Eip;
				Esp = Ctx.Esp;
				if (Esp && gStackBase > Esp) {
					UInt32 Avail = gStackBase - Esp;
					Copied = Avail < StackScanBytes ? Avail : StackScanBytes;
					memcpy(StackBuf, (const void*)Esp, Copied);
				}
			}
			ResumeThread(gMain);

			if (!Eip) return;

			gSamples++;
			int Ph = Phase ? 1 : 0;
			gPhaseCount[Ph]++;

			int Mod = ModuleOf(Eip);
			gModuleSamples[Mod < 0 ? MaxModules : Mod]++;
			Bump(gExcl[Ph], Eip);

			// The leaf frame itself is inclusive too, so a function that is both hot
			// and shallow does not vanish from the inclusive view.
			UInt32 Seen[MaxPerSample];
			int    SeenCount = 0;
			Seen[SeenCount++] = Eip;
			Bump(gIncl, Eip);
			UInt32 Fns[MaxPerSample];
			int    FnCount = 0;
			if (Mod >= 0 && gModules[Mod].Game) BumpFunction(Ph, Eip, Fns, FnCount);

			SeenCount = ScanStack((const UInt32*)StackBuf, Copied / 4, Seen, SeenCount, Ph, Fns, FnCount);

			// Seen holds the leaf, then return addresses in stack order: the chain is its prefix.
			UInt32 Chain[ChainWords] = {};
			for (int w = 0; w < ChainWords && w < SeenCount; w++) Chain[w] = Seen[w];
			BumpChain(gChains, Chain);

			if (Mod >= 0 && gModules[Mod].Game) return;
			UInt32 GameChain[GameChainWords] = {};
			GameChain[0] = Eip;
			for (int s = 1, w = 1; s < SeenCount && w < GameChainWords; s++) {
				int m = ModuleOf(Seen[s]);
				if (m >= 0 && gModules[m].Game) GameChain[w++] = Seen[s];
			}
			BumpChain(gGameChains, GameChain);
		}

		DWORD WINAPI SamplerThread(LPVOID) {
			UInt8* StackBuf = (UInt8*)malloc(StackScanBytes);
			if (!StackBuf) return 0;

			HANDLE Timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
			if (!Timer) Timer = CreateWaitableTimerW(NULL, FALSE, NULL);

			LONGLONG Period100ns = 10000000LL / (gHz > 0 ? gHz : 1000);
			UInt32   Rng = 0x9E3779B9u ^ GetTickCount();

			while (InterlockedCompareExchange(&gRunning, 1, 1) == 1) {
				// Jitter the interval by +/-40%. A fixed period can phase-lock to the
				// game's frame cadence and then systematically over- or under-sample
				// one part of the frame, which would corrupt the render/update split.
				Rng ^= Rng << 13; Rng ^= Rng >> 17; Rng ^= Rng << 5;
				LONGLONG Jittered = Period100ns + (LONGLONG)(Rng % (UInt32)(Period100ns * 4 / 5 + 1)) - Period100ns * 2 / 5;
				if (Jittered < 1000) Jittered = 1000;

				if (Timer) {
					LARGE_INTEGER Due;
					Due.QuadPart = -Jittered;
					SetWaitableTimer(Timer, &Due, 0, NULL, NULL, FALSE);
					WaitForSingleObject(Timer, 100);
				}
				else Sleep(1);

				TakeSample(StackBuf);
			}

			if (Timer) CloseHandle(Timer);
			free(StackBuf);
			return 0;
		}

		// --- symbolization (report time only) ----------------------------------

		typedef DWORD   (WINAPI* SymSetOptions_t)(DWORD);
		typedef BOOL    (WINAPI* SymInitialize_t)(HANDLE, PCSTR, BOOL);
		typedef DWORD64 (WINAPI* SymLoadModuleEx_t)(HANDLE, HANDLE, PCSTR, PCSTR, DWORD64, DWORD, void*, DWORD);
		typedef BOOL    (WINAPI* SymFromAddr_t)(HANDLE, DWORD64, PDWORD64, PSYMBOL_INFO);
		typedef BOOL    (WINAPI* SymCleanup_t)(HANDLE);

		HMODULE           gDbgHelp = NULL;
		SymFromAddr_t     gSymFromAddr = NULL;
		SymCleanup_t      gSymCleanup = NULL;
		// A private handle value, never a real process handle: dbghelp keys its symbol
		// sessions by this, and reusing GetCurrentProcess() would fight any other OBSE
		// plugin (a crash logger, say) that has its own session open.
		HANDLE            gSymProc = (HANDLE)0xB105F00D;

		void SymbolsOpen() {
			gDbgHelp = LoadLibraryA("dbghelp.dll");
			if (!gDbgHelp) { Logger::Log("[Sampler] dbghelp.dll unavailable; reporting raw addresses."); return; }

			SymSetOptions_t   pSetOptions = (SymSetOptions_t)GetProcAddress(gDbgHelp, "SymSetOptions");
			SymInitialize_t   pInitialize = (SymInitialize_t)GetProcAddress(gDbgHelp, "SymInitialize");
			SymLoadModuleEx_t pLoadModule = (SymLoadModuleEx_t)GetProcAddress(gDbgHelp, "SymLoadModuleEx");
			gSymFromAddr = (SymFromAddr_t)GetProcAddress(gDbgHelp, "SymFromAddr");
			gSymCleanup  = (SymCleanup_t)GetProcAddress(gDbgHelp, "SymCleanup");
			if (!pSetOptions || !pInitialize || !pLoadModule || !gSymFromAddr) {
				Logger::Log("[Sampler] dbghelp entry points missing; reporting raw addresses.");
				gSymFromAddr = NULL;
				return;
			}

			char GameDir[MAX_PATH];
			GetModuleFileNameA(NULL, GameDir, MAX_PATH);
			char* Slash = strrchr(GameDir, '\\');
			if (Slash) *Slash = 0;

			char Search[MAX_PATH * 2];
			_snprintf(Search, sizeof(Search) - 1, "%s;%s\\Data\\OBSE\\Plugins", GameDir, GameDir);
			Search[sizeof(Search) - 1] = 0;

			pSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_NO_PROMPTS | SYMOPT_LOAD_ANYTHING);
			if (!pInitialize(gSymProc, Search, FALSE)) {
				Logger::Log("[Sampler] SymInitialize failed; reporting raw addresses.");
				gSymFromAddr = NULL;
				return;
			}
			for (int i = 0; i < gModuleCount; i++)
				pLoadModule(gSymProc, NULL, gModules[i].Path, NULL, gModules[i].Base, gModules[i].Size, NULL, 0);

			Logger::Log("[Sampler] symbols: search path \"%s\"", Search);
		}

		void SymbolsClose() {
			if (gSymCleanup && gSymFromAddr) gSymCleanup(gSymProc);
			if (gDbgHelp) FreeLibrary(gDbgHelp);
			gDbgHelp = NULL; gSymFromAddr = NULL; gSymCleanup = NULL;
		}

		// Resolves Addr to "name+0xoff". SymBase receives the symbol's start address so
		// the inclusive view can merge call sites that land in the same function.
		void Describe(UInt32 Addr, char* Out, int OutSize, UInt32* SymBase) {
			int Mod = ModuleOf(Addr);
			if (SymBase) *SymBase = Addr;

			if (gSymFromAddr) {
				// SYMBOL_INFO carries ULONG64 fields, so the over-allocated tail buffer
				// that holds the name has to be 8-aligned, not merely byte-addressable.
				ULONG64      Buffer[(sizeof(SYMBOL_INFO) + 1024) / sizeof(ULONG64) + 1];
				SYMBOL_INFO* Si = (SYMBOL_INFO*)Buffer;
				memset(Buffer, 0, sizeof(Buffer));
				Si->SizeOfStruct = sizeof(SYMBOL_INFO);
				Si->MaxNameLen   = 1000;
				DWORD64 Disp = 0;
				if (gSymFromAddr(gSymProc, Addr, &Disp, Si)) {
					if (SymBase) *SymBase = (UInt32)Si->Address;
					if (Out && OutSize > 0) {
						_snprintf(Out, OutSize, "%s+0x%X  [%s]", Si->Name, (UInt32)Disp, Mod >= 0 ? gModules[Mod].Name : "?");
						Out[OutSize - 1] = 0;
					}
					return;
				}
			}
			if (Out && OutSize > 0) {
				if (Mod >= 0) _snprintf(Out, OutSize, "%s+0x%X", gModules[Mod].Name, Addr - gModules[Mod].Base);
				else          _snprintf(Out, OutSize, "0x%08X  <no module>", Addr);
				Out[OutSize - 1] = 0;
			}
		}

		// --- report ------------------------------------------------------------

		struct Row { UInt32 Addr; UInt32 Count; };
		bool RowGreater(const Row& a, const Row& b) { return a.Count > b.Count; }

		// MsPerCount converts one sample into milliseconds per frame, so every row is
		// directly comparable against a FrameProfiler bucket without any arithmetic.
		void ReportTable(const Table& T, const char* Title, UInt32 Denominator, double MsPerCount, bool MergeBySymbol, int MaxRows = TopN) {
			Logger::Log("[Sampler]   -- %s --", Title);
			if (!T.Key || !Denominator) { Logger::Log("[Sampler]      (no samples)"); return; }

			std::vector<Row> Rows;
			if (MergeBySymbol) {
				// Merge first, THEN rank: a function entered from six call sites is one
				// hotspot, not six also-rans that each miss the cut.
				std::map<UInt32, UInt32> Merged;
				for (UInt32 i = 0; i < TableSize; i++) {
					if (!T.Key[i]) continue;
					UInt32 Base = T.Key[i];
					Describe(T.Key[i], NULL, 0, &Base);
					Merged[Base] += T.Count[i];
				}
				for (std::map<UInt32, UInt32>::const_iterator it = Merged.begin(); it != Merged.end(); ++it) {
					Row r = { it->first, it->second };
					Rows.push_back(r);
				}
			}
			else {
				for (UInt32 i = 0; i < TableSize; i++) {
					if (!T.Key[i]) continue;
					Row r = { T.Key[i], T.Count[i] };
					Rows.push_back(r);
				}
			}

			std::sort(Rows.begin(), Rows.end(), RowGreater);
			int Shown = (int)Rows.size() < MaxRows ? (int)Rows.size() : MaxRows;
			for (int i = 0; i < Shown; i++) {
				char Name[512];
				Describe(Rows[i].Addr, Name, sizeof(Name), NULL);
				Logger::Log("[Sampler]     %6.2f %%  %8.4f ms/frame  %7u  %s",
					Rows[i].Count * 100.0 / Denominator, Rows[i].Count * MsPerCount, Rows[i].Count, Name);
			}
			Logger::Log("[Sampler]      (%u distinct entries)", (UInt32)Rows.size());
		}

		struct ChainRow { UInt32 Slot; UInt32 Count; };
		bool ChainRowGreater(const ChainRow& a, const ChainRow& b) { return a.Count > b.Count; }
		typedef std::map<UInt32, std::vector<ChainRow> > LeafChains;

		void GroupByLeaf(const ChainTable& T, LeafChains& ByLeaf, std::map<UInt32, UInt32>* LeafTotal) {
			if (!T.Key) return;
			for (UInt32 i = 0; i < TableSize; i++) {
				UInt32 Leaf = T.Key[i * T.Words];
				if (!Leaf) continue;
				ChainRow r = { i, T.Count[i] };
				ByLeaf[Leaf].push_back(r);
				if (LeafTotal) (*LeafTotal)[Leaf] += T.Count[i];
			}
		}

		// One line per distinct chain, ranked; shares are of the leaf's own sample count.
		void LogChainRows(const ChainTable& T, std::vector<ChainRow>& Rows, UInt32 LeafCount, double MsPerCount, int MaxRows, const char* Empty) {
			std::sort(Rows.begin(), Rows.end(), ChainRowGreater);
			for (size_t c = 0; c < Rows.size() && c < (size_t)MaxRows; c++) {
				const UInt32* K = &T.Key[Rows[c].Slot * T.Words];
				char Line[1024];
				int Len = 0;
				Line[0] = 0;
				for (int w = 1; w < T.Words && K[w]; w++) {
					char Frame[200];
					Describe(K[w], Frame, sizeof(Frame), NULL);
					Len += _snprintf(Line + Len, sizeof(Line) - 1 - Len, "%s%s", w > 1 ? "  <-  " : "", Frame);
					if (Len < 0 || Len >= (int)sizeof(Line) - 1) { Len = (int)sizeof(Line) - 1; break; }
				}
				Line[sizeof(Line) - 1] = 0;
				Logger::Log("[Sampler]          %6.2f %%  %8.4f ms/frame   %s", Rows[c].Count * 100.0 / LeafCount,
					Rows[c].Count * MsPerCount, K[1] ? Line : Empty);
			}
		}

		// Who calls the hottest exclusive sites. Grouped by exact leaf address, as the exclusive
		// tables are, because export-only system DLLs would otherwise merge into one "function".
		// A leaf outside the game modules also gets the game call sites that led to it.
		void ReportChains(double MsPerCount) {
			Logger::Log("[Sampler]   -- CALLERS of the top exclusive sites (all phases; caller <- its caller <- ...) --");
			Logger::Log("[Sampler]      first return address is exact for leaves that keep nothing on the stack; deeper ones are heuristic");
			Logger::Log("[Sampler]      'game frames' = first Oblivion.exe / plugin return addresses above a system leaf (heuristic)");
			if (!gChains.Key || !gSamples) { Logger::Log("[Sampler]      (no samples)"); return; }

			LeafChains ByLeaf, GameByLeaf;
			std::map<UInt32, UInt32> LeafTotal;
			GroupByLeaf(gChains, ByLeaf, &LeafTotal);
			GroupByLeaf(gGameChains, GameByLeaf, NULL);

			std::vector<Row> Leaves;
			for (std::map<UInt32, UInt32>::const_iterator it = LeafTotal.begin(); it != LeafTotal.end(); ++it) {
				Row r = { it->first, it->second };
				Leaves.push_back(r);
			}
			std::sort(Leaves.begin(), Leaves.end(), RowGreater);

			for (size_t l = 0; l < Leaves.size() && l < (size_t)ChainLeaves; l++) {
				char Name[512];
				Describe(Leaves[l].Addr, Name, sizeof(Name), NULL);
				Logger::Log("[Sampler]     %8.4f ms/frame  %7u  %s", Leaves[l].Count * MsPerCount, Leaves[l].Count, Name);
				LogChainRows(gChains, ByLeaf[Leaves[l].Addr], Leaves[l].Count, MsPerCount, ChainsPerLeaf, "(no return address found)");

				LeafChains::iterator Game = GameByLeaf.find(Leaves[l].Addr);
				if (Game == GameByLeaf.end()) continue;
				Logger::Log("[Sampler]        game frames (call site <- its callers, up to %d):", GameChainDepth);
				LogChainRows(gGameChains, Game->second, Leaves[l].Count, MsPerCount, GameChainsPerLeaf, "(no game frame found)");
			}
		}

		void Report() {
			double Seconds = gQpcFreq ? (double)(gStopQpc - gStartQpc) / (double)gQpcFreq : 0.0;
			double Inv = gSamples ? 100.0 / gSamples : 0.0;

			UInt32 Frames     = (UInt32)gFrames;
			double MsPerSmpl  = gSamples ? Seconds * 1000.0 / gSamples : 0.0;
			double MsPerCount = Frames ? MsPerSmpl / Frames : 0.0;
			double Fps        = (Frames && Seconds > 0.0) ? Frames / Seconds : 0.0;

			Logger::Log("[Sampler] ==================== report ====================");
			Logger::Log("[Sampler]   %u samples over %.1f s (%.0f Hz effective, %d Hz requested)",
				gSamples, Seconds, Seconds > 0.0 ? gSamples / Seconds : 0.0, gHz);
			Logger::Log("[Sampler]   %u frames, %.1f FPS, %.3f ms/frame", Frames, Fps, Fps > 0.0 ? 1000.0 / Fps : 0.0);
			// Compare ms/frame between runs, not percentages: those are shares of a frame
			// whose length changed, and a frame-capped run parks idle time in update.
			Logger::Log("[Sampler]   phase split:  update %u (%.1f %%, %.3f ms/frame)   render %u (%.1f %%, %.3f ms/frame)",
				gPhaseCount[0], gPhaseCount[0] * Inv, gPhaseCount[0] * MsPerCount,
				gPhaseCount[1], gPhaseCount[1] * Inv, gPhaseCount[1] * MsPerCount);
			if (gDropped)     Logger::Log("[Sampler]   WARNING: %u histogram entries dropped (table full); long tail is under-reported.", gDropped);
			if (gSuspendFail) Logger::Log("[Sampler]   WARNING: %u suspend failures.", gSuspendFail);
			if (gCodeDropped) Logger::Log("[Sampler]   WARNING: %u executable sections did not fit the code table; their returns are missed.", gCodeDropped);
			if (gProbeFaults) Logger::Log("[Sampler]   WARNING: %u return-address candidates faulted (module unloaded) and were dropped.", gProbeFaults);

			SymbolsOpen();

			Logger::Log("[Sampler]   -- modules (exclusive, all samples) --");
			{
				std::vector<Row> Rows;
				for (int i = 0; i < gModuleCount; i++) {
					if (!gModuleSamples[i]) continue;
					Row r = { (UInt32)i, gModuleSamples[i] };
					Rows.push_back(r);
				}
				if (gModuleSamples[MaxModules]) { Row r = { (UInt32)MaxModules, gModuleSamples[MaxModules] }; Rows.push_back(r); }
				std::sort(Rows.begin(), Rows.end(), RowGreater);
				for (size_t i = 0; i < Rows.size() && i < 12; i++)
					Logger::Log("[Sampler]     %6.2f %%  %8.4f ms/frame  %7u  %s", Rows[i].Count * Inv, Rows[i].Count * MsPerCount, Rows[i].Count,
						Rows[i].Addr == MaxModules ? "<outside any module>" : gModules[Rows[i].Addr].Name);
			}

			ReportTable(gExcl[0], "EXCLUSIVE, UPDATE phase (game logic: AI, Havok, animation, scripts)", gPhaseCount[0], MsPerCount, false);
			ReportTable(gExcl[1], "EXCLUSIVE, RENDER phase (inside RenderHook::TrackRender)",            gPhaseCount[1], MsPerCount, false);
			ReportTable(gIncl,    "INCLUSIVE, all samples (heuristic stack scan; merged by function)",   gSamples,       MsPerCount, true);
			if (gFnCount) {
				ReportTable(gInclFn[0], "INCLUSIVE, UPDATE phase, game functions (each at most once per sample; % of the phase)", gPhaseCount[0], MsPerCount, false, TopFunctions);
				ReportTable(gInclFn[1], "INCLUSIVE, RENDER phase, game functions (each at most once per sample; % of the phase)", gPhaseCount[1], MsPerCount, false, TopFunctions);
			}
			else Logger::Log("[Sampler]   (no game-module symbols were enumerated; per-function inclusive tables skipped)");
			ReportChains(MsPerCount);

			SymbolsClose();
			Logger::Log("[Sampler] ================== end report ==================");
		}

		// --- function table (built at Start, on the main thread) ----------------

		typedef BOOL (WINAPI* SymEnumSymbols_t)(HANDLE, ULONG64, PCSTR, PSYM_ENUMERATESYMBOLS_CALLBACK, PVOID);

		BOOL CALLBACK CollectFunctionStart(PSYMBOL_INFO Symbol, ULONG, PVOID Context) {
			const ULONG SymTagFunction = 5, SymTagPublicSymbol = 10;
			if (Symbol->Tag == SymTagFunction || Symbol->Tag == SymTagPublicSymbol)
				((std::vector<UInt32>*)Context)->push_back((UInt32)Symbol->Address);
			return TRUE;
		}

		/// Fills gFnStarts from the game modules' PDBs. They load eagerly, so starting a run hitches
		/// once while Oblivion.pdb is read.
		void BuildFunctionTable() {
			free(gFnStarts);
			gFnStarts = NULL;
			gFnCount = 0;
			HMODULE DbgHelp = LoadLibraryA("dbghelp.dll");
			if (!DbgHelp) return;
			SymSetOptions_t   pSetOptions = (SymSetOptions_t)GetProcAddress(DbgHelp, "SymSetOptions");
			SymInitialize_t   pInitialize = (SymInitialize_t)GetProcAddress(DbgHelp, "SymInitialize");
			SymLoadModuleEx_t pLoadModule = (SymLoadModuleEx_t)GetProcAddress(DbgHelp, "SymLoadModuleEx");
			SymEnumSymbols_t  pEnum       = (SymEnumSymbols_t)GetProcAddress(DbgHelp, "SymEnumSymbols");
			SymCleanup_t      pCleanup    = (SymCleanup_t)GetProcAddress(DbgHelp, "SymCleanup");
			std::vector<UInt32> Starts;
			if (pSetOptions && pInitialize && pLoadModule && pEnum && pCleanup) {
				char GameDir[MAX_PATH];
				GetModuleFileNameA(NULL, GameDir, MAX_PATH);
				char* Slash = strrchr(GameDir, '\\');
				if (Slash) *Slash = 0;
				char Search[MAX_PATH * 2];
				_snprintf(Search, sizeof(Search) - 1, "%s;%s\\Data\\OBSE\\Plugins", GameDir, GameDir);
				Search[sizeof(Search) - 1] = 0;
				pSetOptions(SYMOPT_UNDNAME | SYMOPT_NO_PROMPTS | SYMOPT_LOAD_ANYTHING);
				if (pInitialize(gSymProc, Search, FALSE)) {
					for (int i = 0; i < gModuleCount; i++) {
						if (!gModules[i].Game) continue;
						if (pLoadModule(gSymProc, NULL, gModules[i].Path, NULL, gModules[i].Base, gModules[i].Size, NULL, 0))
							pEnum(gSymProc, gModules[i].Base, "*", CollectFunctionStart, &Starts);
					}
					pCleanup(gSymProc);
				}
			}
			FreeLibrary(DbgHelp);
			std::sort(Starts.begin(), Starts.end());
			Starts.erase(std::unique(Starts.begin(), Starts.end()), Starts.end());
			if (Starts.empty()) return;
			gFnStarts = (UInt32*)malloc(Starts.size() * sizeof(UInt32));
			if (!gFnStarts) return;
			memcpy(gFnStarts, &Starts[0], Starts.size() * sizeof(UInt32));
			gFnCount = (UInt32)Starts.size();
		}

		// --- lifecycle ---------------------------------------------------------

		void Start() {
			// Runs on the main thread, which is exactly what makes the stack ceiling
			// readable straight out of our own TIB.
			NT_TIB* Tib = (NT_TIB*)__readfsdword(0x18);
			gStackBase = (UInt32)Tib->StackBase;

			gMain = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, GetCurrentThreadId());
			if (!gMain) { Logger::Log("[Sampler] OpenThread failed (%u); not starting.", GetLastError()); return; }

			if (!AllocTable(gExcl[0]) || !AllocTable(gExcl[1]) || !AllocTable(gIncl) || !AllocTable(gInclFn[0]) || !AllocTable(gInclFn[1]) ||
				!AllocChains(gChains, ChainWords) || !AllocChains(gGameChains, GameChainWords)) {
				Logger::Log("[Sampler] histogram allocation failed; not starting.");
				FreeTable(gExcl[0]); FreeTable(gExcl[1]); FreeTable(gIncl); FreeTable(gInclFn[0]); FreeTable(gInclFn[1]);
				FreeChains(gChains); FreeChains(gGameChains);
				CloseHandle(gMain); gMain = NULL;
				return;
			}
			memset(gModuleSamples, 0, sizeof(gModuleSamples));
			gSamples = 0; gPhaseCount[0] = gPhaseCount[1] = 0; gDropped = 0; gSuspendFail = 0; gProbeFaults = 0;
			InterlockedExchange(&gFrames, 0);

			BuildModuleTable();
			BuildFunctionTable();

			LARGE_INTEGER f, t;
			QueryPerformanceFrequency(&f); gQpcFreq = f.QuadPart;
			QueryPerformanceCounter(&t);   gStartQpc = t.QuadPart;

			gHz = TheSettingManager->SettingsMain.Develop.ProfileSamplerHz;
			if (gHz < 50)   gHz = 50;
			if (gHz > 8000) gHz = 8000;

			InterlockedExchange(&gRunning, 1);
			gThread = CreateThread(NULL, 0, SamplerThread, NULL, 0, NULL);
			if (!gThread) {
				InterlockedExchange(&gRunning, 0);
				Logger::Log("[Sampler] CreateThread failed (%u); not starting.", GetLastError());
				return;
			}
			SetThreadPriority(gThread, THREAD_PRIORITY_HIGHEST);
			Logger::Log("[Sampler] STARTED at %d Hz, %u modules, %u game-module symbols, stack ceiling 0x%08X. Press the key again to stop and report.",
				gHz, gModuleCount, gFnCount, gStackBase);
		}

		void Stop() {
			LARGE_INTEGER t;
			QueryPerformanceCounter(&t); gStopQpc = t.QuadPart;

			InterlockedExchange(&gRunning, 0);
			if (gThread) {
				// The sampler can be inside a suspend/resume pair; give it room to finish
				// one, because abandoning it there would leave the game frozen.
				if (WaitForSingleObject(gThread, 3000) == WAIT_TIMEOUT)
					Logger::Log("[Sampler] WARNING: sampler thread did not exit in time.");
				CloseHandle(gThread);
				gThread = NULL;
			}
			Logger::Log("[Sampler] STOPPED.");
			Report();

			FreeTable(gExcl[0]); FreeTable(gExcl[1]); FreeTable(gIncl); FreeTable(gInclFn[0]); FreeTable(gInclFn[1]);
			FreeChains(gChains); FreeChains(gGameChains);
			free(gFnStarts); gFnStarts = NULL; gFnCount = 0;
			if (gMain) { CloseHandle(gMain); gMain = NULL; }
		}

	}

	void CheckKey() {
		if (InterlockedCompareExchange(&gRunning, 1, 1) == 1) InterlockedIncrement(&gFrames);
		if (!TheSettingManager) return;
		UInt8 Key = TheSettingManager->SettingsMain.Develop.ProfileSampler;
		if (!Key || !TheKeyboardManager) return;
		if (!TheKeyboardManager->OnKeyDown(Key)) return;   // edge, not level: OnKeyPressed stays true while held
		if (InterlockedCompareExchange(&gRunning, 1, 1) == 1) Stop();
		else Start();
	}

	bool IsRunning() { return InterlockedCompareExchange(&gRunning, 1, 1) == 1; }

	void Begin() { if (!IsRunning()) Start(); }

	void End() { if (IsRunning()) Stop(); }

}
