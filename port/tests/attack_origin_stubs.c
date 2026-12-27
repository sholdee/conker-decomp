/* Stand-ins for test_attack_origin.c: the functions and the data that actormotion.c links, but that the test does not reach.
   They are in a file of their own, because they do not repeat the types of the game headers. */
#include <stdlib.h>

void actor_computeSize(void) { abort(); }
void actor_kill(void) { abort(); }
void aim_updateLock(void) { abort(); }
void bone_updateChainPoseFlags(void) { abort(); }
void cutscene_isActorBound(void) { abort(); }
void effect_sendEventToTypeRange(void) { abort(); }
void event_playSound1Range1800(void) { abort(); }
void event_playSound2Range1800(void) { abort(); }
void event_resolveSoundCommand(void) { abort(); }
void event_runTimedEvents(void) { abort(); }
void math_atan2(void) { abort(); }
void rom_copyUncached(void) { abort(); }
void rom_loadSubTable(void) { abort(); }
void rom_loadTableEntries(void) { abort(); }
void rom_read(void) { abort(); }
void rope_release(void) { abort(); }
void save_recordHit(void) { abort(); }
void screen_startViewFlash(void) { abort(); }
void sound_getPlayingSound(void) { abort(); }
void sound_playActorSound1(void) { abort(); }
void sound_playActorUntracked(void) { abort(); }
void sound_setVoiceParam(void) { abort(); }
void sound_setVoiceSpatial(void) { abort(); }
void sound_startVoice(void) { abort(); }
void sound_startVoiceAt(void) { abort(); }

/* Zero, and as large as the game's own arrays or larger. */
#define DATA(name, size) _Alignas(16) unsigned char name[size]

DATA(gAnimStateProcs, 2048);
DATA(gCurrentActor, 16);
DATA(gCutsceneActorLock, 16);
DATA(gCutsceneUpdateUnboundActors, 16);
DATA(gEventParam, 16);
DATA(gHitAttackerX, 16);
DATA(gHitAttackerY, 16);
DATA(gHitAttackerZ, 16);
DATA(gHitReactionProcs, 2048);
DATA(gHitRoutes, 56 * 8);
DATA(gHitRuleCounts, 56);
DATA(gIsMultiplayer, 16);
DATA(gKnockbackReactions, 20 * 64);
DATA(gModelAnimCounts, 187 * 2);
DATA(gModelBoneCounts, 187 * 2);
DATA(gPlayerCount, 16);
DATA(level, 16);
