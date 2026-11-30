/* PR #84 (names: runtime evidence), A3-cutscene-anim-audio: the --append file of a3-anim-probes.tsv.
 * run: TOOLCHAIN_IMAGE=conker-tc tools/dyntrace/dyntrace.sh --probes tools/dyntrace/names-rt/a3-anim-probes.tsv --append tools/dyntrace/names-rt/a3-anim-rm.c --input stand --frames 3800 --jobs 1 --out OUT L4
 * Reads two bonemtxstate.s words that no C file declares. */
extern s32 gAnimRootMotionAtEnd;
extern s32 gAnimChannelOffset;
s32 dyn_rmAtEnd(void) { return gAnimRootMotionAtEnd; }
s32 dyn_chanOfs(void) { return gAnimChannelOffset; }
