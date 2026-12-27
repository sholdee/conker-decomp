#include <ultra64.h>
#include "conker/actor.h"
#include "conker/blood.h"
#include "conker/boot.h"
#include "conker/collision.h"
#include "conker/cont.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/level.h"
#include "conker/particle.h"
#include "conker/save.h"
#include "conker/screen.h"
#include "conker/weapon.h"
#include "conker/zone.h"
#include "version.h"

// Spawns one of several effects at the point gHitPointX, picked by obj's id. The splash hit reactions
// (effect_hitReactSplash, effect_hitReactSmallSplash) call it. It also runs an anti-tamper check (below).
void effect_spawnHitSplash(Actor *obj, u8 small, u8 owner, s32 list) {
    Vec3f pos;
    CollisionHit ground;
    u8 type;

    collision_initHitFromObject(&ground, obj);
    pos.x = gHitPointX;
    pos.y = gHitPointY;
    pos.z = gHitPointZ;
#if VERSION >= VERSION_US
    {
        /* Anti-tamper check: sums (XOR) the code of zone_updateActor, up to zone_isOutside, expects
           0xA3C35D52 (EU 0xA3C3636E: the code there calls and reads other addresses); on a mismatch it
           writes a random value at a random offset from gPageSlots (the TLB slot table that maps the game
           code). If what it calls or reads moves, the sum changes (tools/dyntrace switches it off).
           effect_spawnImpactRing checksums this function. */
        u32 addr;
        u32 sum;
        u32 end;
        s32 pad; // matching: IDO needs the extra stack slot

        addr = (u32)&zone_updateActor;
        end = (u32)&zone_isOutside;
        sum = 0;
        for (; addr < end; addr += 4) {
            /* port: a code-sum check (ADR 0008): the host's code is not the N64's */
#ifndef NATIVE_PORT
            sum ^= *(u32 *)addr;
#endif
        }
#if VERSION == VERSION_EU
        if (sum != 0xA3C3636E) {
#else
        if (sum != 0xA3C35D52) {
#endif
            /* port: a code-sum check (ADR 0008): the host's code is not the N64's */
#ifndef NATIVE_PORT
            addr = (u32)&gPageSlots[(osGetCount() & 0xFF) * 8]; // matching: reuses addr's register
            *(s32 *)addr = osGetCount() & 0x3FFFF7;
#endif
        }
    }
#endif
    if (obj->character_type == MODEL_RAREWARE || obj->character_type == MODEL_RAREWARE || obj->character_type == MODEL_VAULT_DOOR || obj->character_type == MODEL_FRANKY_PITCHFORK || obj->character_type == MODEL_RED_LADY_COG || obj->character_type == MODEL_ROCKMAN || obj->character_type == MODEL_TURRET_SEARCHLIGHT || obj->character_type == MODEL_MR_BIG_COG || obj->character_type == 0x1B || obj->character_type == MODEL_GIANT_FEMALE_BOX || obj->character_type == MODEL_TANK || obj->character_type == MODEL_CLANG_GOBLIN || obj->character_type == 0x2A || obj->character_type == MODEL_THE_BOILER || obj->character_type == MODEL_RON_THE_PAINTPOT || obj->character_type == MODEL_REG_THE_PAINTBRUSH || obj->character_type == MODEL_ROLLED_UP_ROCKMAN || obj->character_type == MODEL_MONK_GOBLIN_STONE_TABLET || obj->character_type == MODEL_TNT_IMP || obj->character_type == MODEL_ROCKMAN_BOW_TIE || obj->character_type == MODEL_FIRE_IMP || obj->character_type == MODEL_ANVIL || obj->character_type == MODEL_FLAMETHROWER_IMP || obj->character_type == MODEL_HAYBOT_COMBAT_ARMOR || obj->character_type == MODEL_BLUE_LADY_COG || obj->character_type == MODEL_ROBO_SPIDER || obj->character_type == MODEL_HIGGINS_BOAT || obj->character_type == MODEL_SUBMARINE || obj->character_type == MODEL_GREEN_LADY_COG || obj->character_type == MODEL_AERIAL_BOMB || obj->character_type == MODEL_TURRET_BARRELS || obj->character_type == MODEL_TEDIFUNKIN_U47_ICBM || obj->character_type == MODEL_SEVERED_HAYBOT_TORSO || obj->character_type == MODEL_CARL_AND_QUENTIN || obj->character_type == 0x55 || obj->character_type == MODEL_NINTENDO || obj->character_type == MODEL_MILITARY_PLANE_TAIL_SECTION || obj->character_type == MODEL_HANGING_METAL_BOX || obj->character_type == MODEL_SMALL_METAL_BOX || obj->character_type == 0x62 || obj->character_type == MODEL_SEVERED_HAYBOT_HAND || obj->character_type == MODEL_AMMO_BOX || obj->character_type == MODEL_MILITARY_PLANE || obj->character_type == MODEL_NINTENDO_CHAINSAWED || obj->character_type == MODEL_GREGG_THE_GRIM_REAPER_SCYTHE || obj->character_type == MODEL_CANNON_BARREL || obj->character_type == MODEL_TANK_LARGE || obj->character_type == MODEL_REAGAN || obj->character_type == MODEL_FRANKY_PITCHFORK_SEVERED_HEAD || obj->character_type == MODEL_FLASHLIGHT || obj->character_type == MODEL_MR_BARREL || obj->character_type == MODEL_CONKER_MECH_SUIT || obj->character_type == MODEL_BAZOOKA_ROCKET || obj->character_type == MODEL_DO_NOT_PUSH_BUTTON || obj->character_type == MODEL_BOMB || obj->character_type == MODEL_KEY || obj->character_type == MODEL_THE_GROTESQUE || obj->character_type == MODEL_BRONTOSAURUS || obj->character_type == MODEL_ROCKWOMAN || obj->character_type == MODEL_DANGLING_ELECTRICAL_CABLE || obj->character_type == MODEL_MECHANICAL_FISH_BOMB || obj->character_type == MODEL_HEINRICH_INNER_JAW || obj->character_type == MODEL_BONE_WORM || obj->character_type == MODEL_RAPTOR_EGG || obj->character_type == MODEL_BRASS_BALL || obj->character_type == MODEL_GREGG_THE_GRIM_REAPER_HOODED || obj->character_type == MODEL_GREGG_THE_GRIM_REAPER_WITHOUT_ROBE || obj->character_type == MODEL_WEASEL_BAND_DOUBLE_BASS || obj->character_type == MODEL_WEASEL_BAND_CLARINET || obj->character_type == MODEL_WEASEL_BAND_DRUMMER) { // matching: the repeated first id test is in the original
        weapon_spawnImpactBurst(&pos, owner, list);
        return;
    }
    if (obj->character_type == MODEL_WASP || obj->character_type == MODEL_WASP || obj->character_type == MODEL_QUEEN_BEE || obj->character_type == MODEL_BEEHIVE || obj->character_type == MODEL_CHEESE || obj->character_type == MODEL_BEEHIVE_TURRET || obj->character_type == MODEL_DUNG_BEETLE || obj->character_type == MODEL_TEDIZ || obj->character_type == MODEL_MILITARY_PARACHUTE || obj->character_type == MODEL_HEINRICH || obj->character_type == MODEL_TEDIZ_AMMUNITION_BELT || obj->character_type == MODEL_MR_KING_BEE || obj->character_type == MODEL_TEDIZ_VARIANT_1 || obj->character_type == MODEL_TEDIZ_VARIANT_2 || obj->character_type == MODEL_WASP_LARVA || obj->character_type == MODEL_TEDIZ_VARIANT_3 || obj->character_type == MODEL_MACHINE_GUN_TURRET || obj->character_type == MODEL_TEDIZ_DOCTOR || obj->character_type == MODEL_WASP_WAYNE || obj->character_type == MODEL_LARGE_WASP || obj->character_type == MODEL_THIN_WASP || obj->character_type == MODEL_TEDIZ_BROAD_SHOULDERED_VARIANT) { // matching: repeated first test, as above
        type = 1;
    } else if (obj->character_type == MODEL_CONKER || obj->character_type == MODEL_CONKER_LOD1 || obj->character_type == MODEL_CONKER_LOD2 || obj->character_type == MODEL_CONKER_LOD3 || obj->character_type == MODEL_CONKER_LOD4 || obj->character_type == MODEL_CONKER_MATRIX_OUTFIT || obj->character_type == MODEL_BULLFISH_BRUTE || obj->character_type == MODEL_CATFISH || obj->character_type == MODEL_WEASEL_GUARD_TALL_VARIANT || obj->character_type == MODEL_WEASEL_GUARD_SHORT_SHIELD_VARIANT || obj->character_type == MODEL_UGA_BUGA_BLUE_HEADGEAR || obj->character_type == MODEL_CATFISH_REMAINS || obj->character_type == MODEL_BULL || obj->character_type == MODEL_MARVIN_THE_MOUSE || obj->character_type == MODEL_MARVINS_BONES || obj->character_type == MODEL_MARVINS_BODY || obj->character_type == MODEL_MONK_GOBLIN || obj->character_type == MODEL_DINO_BABY || obj->character_type == MODEL_WEASEL_PATTERNED_SHIRT || obj->character_type == MODEL_EARTHWORM || obj->character_type == MODEL_BAT_BROWN || obj->character_type == MODEL_RAPTOR || obj->character_type == MODEL_BUGA_THE_KNUT || obj->character_type == MODEL_SHC_SOLDIER || obj->character_type == MODEL_PRIVATE_RODENT || obj->character_type == MODEL_SEVERED_UGA_BUGA_TORSO || obj->character_type == MODEL_JUGGA || obj->character_type == MODEL_BROWN_SACK || obj->character_type == MODEL_ELECTRIC_EEL || obj->character_type == MODEL_BERRI || obj->character_type == MODEL_PANTHER_KING || obj->character_type == MODEL_COW || obj->character_type == MODEL_SHC_SOLDIER_VARIANT || obj->character_type == MODEL_DON_WEASO || obj->character_type == MODEL_SHC_SERGEANT || obj->character_type == MODEL_UGA_BUGA_RED_TUNIC || obj->character_type == MODEL_UGA_BUGA_SUNGLASSES || obj->character_type == MODEL_BERRI_MATRIX_OUTFIT || obj->character_type == MODEL_WEASEL_BLACK_HELMET_AND_UNIFORM || obj->character_type == MODEL_CONKER_BAT || obj->character_type == MODEL_ENEMY_BAT || obj->character_type == MODEL_VILLAGER_BROWN_HAT || obj->character_type == MODEL_VILLAGER_STRIPED_BONNET || obj->character_type == MODEL_ZOMBIE_DARK_SUIT || obj->character_type == MODEL_ZOMBIE_PURPLE_DRESS || obj->character_type == MODEL_COUNT_BATULA_BAT || obj->character_type == MODEL_COUNT_BATULA || obj->character_type == MODEL_RAPTOR_RED || obj->character_type == MODEL_CONKER_BOUND_IN_ROPE || obj->character_type == MODEL_SHC_SERGEANT_VARIANT || obj->character_type == MODEL_MARVIN_THE_MOUSE_PATCHED_UP || obj->character_type == MODEL_BARTENDER || obj->character_type == MODEL_COW_RIB_CAGE) {
        type = 0;
    } else if (obj->character_type == MODEL_POO_BALL || obj->character_type == MODEL_POO_BALL || obj->character_type == MODEL_MIGHTY_POO || obj->character_type == MODEL_POO_HAND) {
        type = 2;
    } else if (obj->character_type == MODEL_GREEN_HANGING_OOZE) {
        type = 6;
    } else if (obj->character_type == MODEL_SWEET_CORN) {
        type = 5;
    } else {
        return;
    }
    if (small) {
        particle_spawnSmallSplashAndDrops(&pos, &ground, type, owner, list);
        return;
    }
    particle_spawnSplashAndDrops(&pos, &ground, type, owner, list);
}

void effect_hitReactSplash(Actor *self, Actor *other, u8 *result) {
    effect_spawnHitSplash(other, FALSE, 0xFF, 1);
}

void effect_hitReactSmallSplash(self, other, result)
    Actor *self;
    Actor *other;
    u8 *result;
{
    effect_spawnHitSplash(other, TRUE, 0xFF, 1);
}

void effect_hitReactLavaBoulder(Actor *self, Actor *other, u8 *result) {
    switch (other->character_type) {
    case MODEL_CONKER:
    case MODEL_CONKER_LOD1:
    case MODEL_CONKER_LOD2:
    case MODEL_CONKER_LOD3:
    case MODEL_CONKER_LOD4:
        particle_startActorEmitter(other, 10, 0, 1, 0xFF, 1, "effects_impact_lavaboulder");
        break;
    }
}

void effect_hitReactFireImp(Actor *self, Actor *other, u8 *result) {
    switch (other->character_type) {
    case MODEL_CONKER:
    case MODEL_CONKER_LOD1:
    case MODEL_CONKER_LOD2:
    case MODEL_CONKER_LOD3:
    case MODEL_CONKER_LOD4:
        particle_startActorEmitter(other, 12, 0, 1, 0xFF, 1, "effects_impact_fireimp");
        break;
    }
}


// Spawns a burst of effects from other when its id is 0-4.
void effect_spawnSprayAndDrip(Actor *self, Actor *other) {
    SplashSpraySpec burst;
    CollisionHit ground;

    switch (other->character_type) {
    case MODEL_CONKER:
    case MODEL_CONKER_LOD1:
    case MODEL_CONKER_LOD2:
    case MODEL_CONKER_LOD3:
    case MODEL_CONKER_LOD4:
        break;
    default:
        return;
    }

    blood_attachSprayDrip(other, 0.6f, 90, 0xFF, 1);
    collision_initHitFromObject(&ground, other);
    burst.spray.pos.x = other->xpos;
    burst.spray.pos.y = other->ypos + 50.0f;
    burst.spray.pos.z = other->zpos;
    burst.spray.scaleBase = 6.0f;
    burst.spray.countBase = 12;
    burst.spray.countRange = 5;
    burst.angles.yawRange = 0xFF;
    burst.angles.pitchBase = -0x3F;
    burst.angles.yawBase = 0;
    burst.angles.pitchRange = 0x23;
    burst.spray.itemCountBase = 3;
    burst.spray.itemCountRange = 2;
    burst.spray.lifeBase = 30;
    burst.spray.lifeRange = 30;
    burst.spray.alphaBase = 100;
    burst.spray.alphaRange = 100;
    burst.spray.fadeStart = 16;
    burst.spray.fadeRate = 15;
    burst.spray.material = 0;
    burst.spray.kind = 0;
    burst.spray.scaleRange = 3.0f;
    burst.spray.sizeBase = 0.21f;
    burst.spray.sizeRange = 0.406f;
    burst.spray.speedBase = 13.0f;
    burst.spray.speedRange = 8.0f;
    burst.spray.burstChance = 0.3f;
    particle_spawnSplashSprayAtAngles(&burst.angles, &burst.spray, &ground, 0xFF, 1);
}

void effect_hitReactStripsSprayAndDrip(Actor *self, Actor *other, u8 *result) {
    blood_attachMirroredStrips(self, 500, 0xFF, 1);
    effect_spawnSprayAndDrip(self, other);
}

// Spawns a burst of effects above other, aimed by self's facing angle, unless other's kind forbids it.
void effect_hitReactBloodSpray(Actor *self, Actor *other, u8 *result) {
    Vec3f pos;
    s16 facingYaw;
    SplashSpraySpec burst;

    facingYaw = (self->langle >> 8) - 0x40; // unk7A is a u16 angle; >> 8 makes it a byte angle
    pos.x = other->xpos;
    pos.y = other->ypos + 270.0;
    pos.z = other->zpos;
#if VERSION >= VERSION_US
    {
        CollisionHit ground;
        s32 kind;
        s32 profile;

        collision_initHitFromObject(&ground, other);
        kind = blood_getProfile(other);
        if (kind != 0x63) {
            profile = gBloodProfiles[kind].bloodKind;
            if (profile != 2) {
                burst.spray.pos = pos;
                burst.spray.scaleBase = 6.699999809f;
                burst.spray.scaleRange = 2.329999924f;
                burst.spray.sizeBase = 0.6800000072f;
                burst.spray.sizeRange = 0.0f;
                burst.spray.speedBase = 4.400000095f;
                burst.spray.countBase = 15;
                burst.spray.countRange = 12;
                burst.angles.yawBase = facingYaw - 0x40;
                burst.angles.yawRange = 0x80;
                burst.angles.pitchBase = -0xA0;
                burst.angles.pitchRange = 0x20;
                burst.spray.itemCountBase = 3;
                burst.spray.itemCountRange = 1;
                burst.spray.lifeBase = 31;
                burst.spray.lifeRange = 19;
                burst.spray.alphaBase = 155;
                burst.spray.alphaRange = 100;
                burst.spray.fadeStart = 16;
                burst.spray.fadeRate = 15;
                burst.spray.material = 0;
                burst.spray.speedRange = 5.300000191f;
                burst.spray.burstChance = 0.5f;
                if (profile == 1) {
                    burst.spray.kind = 1;
                } else {
                    burst.spray.kind = 0;
                }
                particle_spawnSplashSprayAtAngles(&burst.angles, &burst.spray, &ground, 0xFF, 1);
                blood_attachBleedDrip(other, 0xFF, 1);
            }
        }
    }
#else
    {
        CollisionHit ground;

        collision_initHitFromObject(&ground, other);
        burst.spray.pos = pos;
        burst.spray.scaleBase = 6.699999809f;
        burst.spray.scaleRange = 2.329999924f;
        burst.spray.sizeBase = 0.6800000072f;
        burst.spray.sizeRange = 0.0f;
        burst.spray.speedBase = 4.400000095f;
        burst.spray.countBase = 15;
        burst.spray.countRange = 12;
        burst.angles.yawBase = facingYaw - 0x40;
        burst.angles.yawRange = 0x80;
        burst.angles.pitchBase = -0xA0;
        burst.angles.pitchRange = 0x20;
        burst.spray.itemCountBase = 3;
        burst.spray.itemCountRange = 1;
        burst.spray.lifeBase = 31;
        burst.spray.lifeRange = 19;
        burst.spray.alphaBase = 155;
        burst.spray.alphaRange = 100;
        burst.spray.fadeStart = 16;
        burst.spray.fadeRate = 15;
        burst.spray.material = 0;
        burst.spray.speedRange = 5.300000191f;
        burst.spray.burstChance = 0.5f;
        burst.spray.kind = 0;
        particle_spawnSplashSprayAtAngles(&burst.angles, &burst.spray, &ground, 0xFF, 1);
        blood_attachBleedDrip(other, 0xFF, 1);
    }
#endif
}

void effect_hitReactJointImpactAndDrip(Actor *self, Actor *other, u8 *result) {
#if VERSION >= VERSION_US
    effect_spawnJointImpact(self, other);
    effect_startJointEmitterTask(self, other, 1000, 0xFF, 0);
#endif
    switch (other->character_type) {
    case MODEL_CONKER:
    case MODEL_CONKER_LOD1:
    case MODEL_CONKER_LOD2:
    case MODEL_CONKER_LOD3:
    case MODEL_CONKER_LOD4:
#if VERSION < VERSION_US
        /* debug: the impact and its emitter only for Conker */
        effect_spawnJointImpact(self);
#endif
        blood_attachImpactDrip(other, 0xFF, 1);
#if VERSION < VERSION_US
        effect_startJointEmitterTask(self, 1000, 0xFF, 0);
#endif
        break;
    }
}

// For ids 0-4 and 0x53, spawns a burst of effects above other and calls cont_spawnRumble.
void effect_hitReactSprayAndRumble(Actor *self, Actor *other, u8 *result) {
    Vec3f pos;

    switch (other->character_type) {
    case MODEL_CONKER:
    case MODEL_CONKER_LOD1:
    case MODEL_CONKER_LOD2:
    case MODEL_CONKER_LOD3:
    case MODEL_CONKER_LOD4:
    case MODEL_RAPTOR:
        pos.x = other->xpos;
        pos.y = other->ypos + 95.0f;
        pos.z = other->zpos;
        {
            SplashSpraySpec burst;
            CollisionHit ground;
            RumbleParams params;

            collision_initHitFromObject(&ground, other);
            burst.spray.pos = pos;
            burst.spray.scaleBase = 10.0f;
            burst.spray.countBase = 15;
            burst.spray.countRange = 10;
            burst.angles.yawRange = 0xFF;
            burst.angles.pitchBase = -0x3F;
            burst.angles.yawBase = 0;
            burst.angles.pitchRange = 0x39;
            burst.spray.itemCountBase = 3;
            burst.spray.itemCountRange = 2;
            burst.spray.lifeBase = 70;
            burst.spray.lifeRange = 22;
            burst.spray.alphaBase = 155;
            burst.spray.alphaRange = 100;
            burst.spray.fadeStart = 16;
            burst.spray.fadeRate = 15;
            burst.spray.material = 0;
            burst.spray.kind = 0;
            burst.spray.scaleRange = 5.0f;
            burst.spray.sizeBase = 0.6750000119f;
            burst.spray.sizeRange = 0.2310000062f;
            burst.spray.speedBase = 5.0f;
            burst.spray.speedRange = 25.10000038f;
            burst.spray.burstChance = 0.5f;
            particle_spawnSplashSprayAtAngles(&burst.angles, &burst.spray, &ground, 0xFF, 1);
            params.flags = 1;
            params.duration = (math_random() % 11U) + 20;
            params.strength = 8;
            params.updateKind = -1;
            params.playerMask = 1;
            cont_spawnRumble(&params, 0, 0xFF, 0);
        }
        break;
    }
}

void effect_hitReactNone(Actor *self, Actor *other, u8 *result) {
}

// Calls screen_spawnFade when gHumanCount == 1 and self's mv->unk1A0 cooldown has run out, then restarts it.
void effect_spawnHitScreenFade(s32 mode, Actor *self, Actor *other) {
    if (gHumanCount == 1 && self->playernumber == 0 && (D_800E9D00 & 8) && self->mv->unk1A0 == 0) {
        screen_spawnFade(mode, self, other);
#if VERSION == VERSION_EU
        self->mv->unk1A0 = 1000; /* 5/6 of US, presumably for PAL's 50 Hz */
#else
        self->mv->unk1A0 = 1200;
#endif
    }
}

void effect_hitReactHeadShot(Actor *self, Actor *other, u8 *result) {
    actor_applyHeadShot(other);
    blood_spawnBoneHit(other, 0xFF, 1);
    effect_spawnHitScreenFade(0, self, other);
}

// Collapses bones 1-15 (hiddenBones) and, for ids 0x75 and 0x80, creates an id-specific part set.
void effect_collapseBones1To15(Actor *obj) {
    s32 setId;

    obj->hiddenBones |= 0xFFFE;
    setId = -1;
    switch (obj->character_type) {
    case MODEL_TEDIZ_VARIANT_2:
        setId = 0x73;
        break;
    case MODEL_SHC_SOLDIER_VARIANT:
        setId = 0x72;
        break;
    }
    if (setId != -1) {
        collision_createPartSet(obj, setId, 1.0f, 0);
    }
}

void effect_bleedAndCollapseBones1To15(Actor *obj) {
    s32 kind;

    kind = blood_getProfile(obj);
#if VERSION >= VERSION_US
    if (kind != 0x63) {
        blood_startBleeding(obj, kind, 0);
    }
#else
    blood_startBleeding(obj, kind, 0);
#endif
    blood_spawnHitEffects(obj, 1, 1, 1, 1, 1, 0xFF, 1);
    effect_collapseBones1To15(obj);
}

/* gHitReactionProcs[22]; 0x53 is MODEL_RAPTOR (census: tools/dyntrace/dyntrace.sh --focus 0x53,0x54,0x59,0x64,0x65,0x69,0x6A --frames 3210 L20). */
void effect_hitReactCollapseUnlessRaptor(Actor *self, Actor *other, u8 *result) {
#if VERSION >= VERSION_US
    if (other->character_type == MODEL_RAPTOR) {
        effect_hitReactSplash(self, other, result);
        return;
    }
#endif
    effect_bleedAndCollapseBones1To15(other);
#if VERSION < VERSION_US
    actor_throwGrenade(other);
#endif
    effect_spawnHitScreenFade(1, self, other);
}

void effect_hitReactKill(Actor *self, Actor *other, u8 *result) {
    switch (other->character_type) {
    case MODEL_UGA_BUGA_BLUE_HEADGEAR:
        blood_spawnHitEffects(other, 1, 1, 1, 1, 0, 0xFF, 1);
        func_15145A50(other);
        /* fallthrough */
    case MODEL_POPPET:
        if (other->attach_char != 0) {
            s32 slot = other->attach_char - 1;

            movement_obj[slot].intelwalk = 10;
            movement_obj[slot].scriptCmd = NULL;
            other->attach_char = 0;
        }
        break;
    case MODEL_CONKER:
    case MODEL_CONKER_LOD1:
    case MODEL_CONKER_LOD2:
    case MODEL_CONKER_LOD3:
    case MODEL_CONKER_LOD4:
    case MODEL_WEASEL_GUARD_TALL_VARIANT:
    case MODEL_WEASEL_GUARD_SHORT_SHIELD_VARIANT:
    case MODEL_WEASEL_PATTERNED_SHIRT:
    case MODEL_SHC_SOLDIER:
    case MODEL_TEDIZ:
    case MODEL_PRIVATE_RODENT:
    case MODEL_TEDIZ_AMMUNITION_BELT:
    case MODEL_TEDIZ_VARIANT_1:
    case MODEL_TEDIZ_VARIANT_2:
    case MODEL_TEDIZ_VARIANT_3:
    case MODEL_SHC_SOLDIER_VARIANT:
    case MODEL_SHC_SERGEANT:
    case MODEL_UGA_BUGA_RED_TUNIC:
    case MODEL_UGA_BUGA_SUNGLASSES:
    case MODEL_CONKER_MATRIX_OUTFIT:
    case MODEL_WEASEL_BLACK_HELMET_AND_UNIFORM:
    case MODEL_VILLAGER_BROWN_HAT:
    case MODEL_VILLAGER_STRIPED_BONNET:
    case MODEL_ZOMBIE_DARK_SUIT:
    case MODEL_ZOMBIE_PURPLE_DRESS:
    case MODEL_SHC_SERGEANT_VARIANT:
    case MODEL_TEDIZ_BROAD_SHOULDERED_VARIANT:
    case MODEL_GREGG_THE_GRIM_REAPER_HOODED:
    case MODEL_GREGG_THE_GRIM_REAPER_WITHOUT_ROBE:
        blood_spawnHitEffects(other, 1, 1, 1, 1, 0, 0xFF, 1);
        func_15145A50(other);
        actor_kill(other, 6);
        if (other->mv != NULL && other->mv->GrenadeThrowState != 0) {
#if VERSION == VERSION_EU
            actor_throwGrenade(other, FALSE);
#else
            actor_throwGrenade(other);
#endif
        }
        break;
    }
}

void effect_hitReactSetOnFire(Actor *self, Actor *other, u8 *result) {
    effect_setOnFire(self, other, FALSE);
}

void effect_hitReactSetOnFireDamaging(Actor *self, Actor *other, u8 *result) {
    effect_setOnFire(self, other, TRUE);
}

#if VERSION >= VERSION_US
void effect_hitReactLava(Actor *self, Actor *other, u8 *result) {
    CollisionHit ground;

    if (gIsMultiplayer != 0) {
        effect_hitReactSetOnFireDamaging(self, other, result);
    } else {
        particle_startActorEmitter(other, 11, 0, 1, 0xFF, 1, "effects_impact_lava");
    }
    collision_initHitFromObject(&ground, other);
    particle_spawnGroundCluster((Vec3f *)&other->xpos, &ground, 0xFF, 1); // xpos, ypos, zpos as one Vec3f
}
#endif

void effect_hitReactImpactDebris(Actor *self, Actor *other, u8 *result) {
    if (other->character_type == MODEL_EARTHWORM || other->character_type == MODEL_BONE_WORM) {
        effect_spawnActorImpactDebris(other, self, 0xFF, 1);
    }
}

void effect_hitReactFlashAndKill(Actor *self, Actor *other, u8 *result) {
    u8 killResult;
    u32 rand1;
    u32 rand0;

    killResult = 0;
    if (other->CameraPtr != NULL) {
        rand0 = math_random();
        rand1 = math_random();
        screen_spawnFlash(0xFF, 0xFF, 0xFF, 0xFF, rand1 % 11 + 35, other->CameraPtr->CNumber, 0xFF, 1);
        if (rand0) { } // matching: keeps the unused first random value live across the second call
    }
    effect_hitReactKill(self, other, &killResult);
}

void effect_hitReactBulletHitAndKill(Actor *self, Actor *other, u8 *result) {
    Vec3f pos;

    pos.x = other->xpos;
    pos.y = other->ypos + 50.0f;
    pos.z = other->zpos;
    weapon_spawnObjectHit(&pos, other, 1, 0xFF, 1);
    blood_spawnHitEffects(other, 0, 0, 1, 0, 0, 0xFF, 1);
    func_15145A50(other);
    actor_kill(other, 6);
}

void effect_setOnFire(self, other, damaging)
Actor *self;
Actor *other;
u8 damaging;
{
    PeriodicObject *spawned;
    PeriodicTrigger trigger;

    particle_sendActorGoneToEmitters(other);
    switch (other->character_type) {
    case MODEL_CONKER: case MODEL_CONKER_LOD1: case MODEL_CONKER_LOD2: case MODEL_CONKER_LOD3: case MODEL_CONKER_LOD4: case MODEL_WEASEL_GUARD_TALL_VARIANT: case MODEL_WEASEL_GUARD_SHORT_SHIELD_VARIANT: case MODEL_UGA_BUGA_BLUE_HEADGEAR:
    case MODEL_WEASEL_PATTERNED_SHIRT: case MODEL_BAT_BROWN: case MODEL_RAPTOR: case MODEL_SHC_SOLDIER: case MODEL_TEDIZ: case MODEL_TEDIZ_AMMUNITION_BELT: case MODEL_GREGG_THE_GRIM_REAPER_SCYTHE: case MODEL_TEDIZ_VARIANT_1:
    case MODEL_TEDIZ_VARIANT_2: case MODEL_TEDIZ_VARIANT_3: case MODEL_SHC_SOLDIER_VARIANT: case MODEL_SHC_SERGEANT: case MODEL_UGA_BUGA_RED_TUNIC: case MODEL_UGA_BUGA_SUNGLASSES: case MODEL_CONKER_MATRIX_OUTFIT: case MODEL_WEASEL_BLACK_HELMET_AND_UNIFORM:
    case MODEL_PROFESSOR_VON_KRIPLESPAC: case MODEL_VILLAGER_BROWN_HAT: case MODEL_VILLAGER_STRIPED_BONNET: case MODEL_ZOMBIE_DARK_SUIT: case MODEL_ZOMBIE_PURPLE_DRESS: case MODEL_SHC_SERGEANT_VARIANT: case MODEL_TEDIZ_BROAD_SHOULDERED_VARIANT: case MODEL_GREGG_THE_GRIM_REAPER_HOODED:
    case MODEL_GREGG_THE_GRIM_REAPER_WITHOUT_ROBE:
        if (gIsMultiplayer != 0) {
            trigger.interval = 0x7D;
            trigger.elapsed = 5;
            if (self->character_type == 0xFF && self->owner != 0) { // an id-0xFF object names its owner by slot + 1
                trigger.target = &movement_obj[self->owner - 1];
            } else {
                trigger.target = self;
            }
#ifdef NATIVE_PORT /* port: phase 6, literal size (question 49): the wrapper reserves the emitter and four bytes, so include the remaining alignment gap before the trigger */
            spawned = particle_startAnchorEmitter(other, 0, 250, damaging ? 0 : -1, damaging ? 0 : -1, 8, damaging ? 1 : 0,
                                                  damaging ? (s32)(sizeof(PeriodicObject) - sizeof(AnchorEmitter) - 4) : 0, 0xFF, 1);
#else
            spawned = particle_startAnchorEmitter(other, 0, 250, damaging ? 0 : -1, damaging ? 0 : -1, 8, damaging ? 1 : 0, damaging ? 12 : 0, 0xFF, 1);
#endif
            if (spawned != NULL && damaging != 0) {
                memcpy(&spawned->trigger, &trigger, sizeof(trigger));
                {
                    ActorCtl *ext = other->mv;

                    if (ext != NULL) {
                        ext->on_fire = 1;
                    }
                }
            }
        } else {
            particle_startAnchorEmitter(other, 0, 300, -1, -1, 8, 0, 0, 0xFF, 1);
        }
        break;
    }
}


// Kills obj and spawns a copy of it; the two are thrown apart with random velocities.
void effect_killAndSplitActor(Actor *obj) {
    Actor *copy;

    obj->energy = 0;
    actor_kill(obj, 5);
    effect_collapseBones1To15(obj);
    obj->type = ACTOR_TYPE_SPIN_DOWN;
    obj->speed = -3.0f;
    obj->unkBC = -10.0f - (math_random() % 5U);
    obj->unk148 = (math_random() % 10U) - 5.0f;
    obj->yspd = 0.0f;
    obj->ygrav = 0.0f;
    copy = actor_alloc();
    copy->type = ACTOR_TYPE_SPIN_DOWN;
    copy->character_type = obj->character_type;
    copy->imune = 0xFF;
    copy->stunned = 0xFF;
    copy->xpos = obj->xpos;
    copy->ypos = obj->ypos;
    copy->zpos = obj->zpos;
    copy->theta = obj->theta;
    copy->angle = obj->angle;
    copy->langle = obj->langle;
    copy->vtilt = obj->vtilt;
    copy->scale_xz = obj->scale_xz;
    copy->scale_y = obj->scale_y;
    copy->speed = 10.0f;
    copy->unkBC = (math_random() % 5U) + 10.0f;
    copy->unk148 = (math_random() % 10U) - 5.0f;
    copy->swapTexture[0] = obj->swapTexture[0];
    copy->swapTexture[1] = obj->swapTexture[1];
    copy->eyeClosed[0] = obj->eyeClosed[0];
    copy->eyeClosed[1] = obj->eyeClosed[1];
    copy->eyeCode[0] = obj->eyeCode[0];
    copy->eyeCode[1] = obj->eyeCode[1];
    copy->angle += (math_random() % 10922U) - 65536.0f / 12;
    copy->theta = (obj->angle + 0x4000) * (360.0f / 65536);
    copy->noshove = obj->noshove;
    copy->hiddenBones |= 0x0FFF0000;
    collision_allocAnimState(copy, obj->animseq.uh, 0, obj->animsp);
    level_spawnBloodStrip(obj, 0);
    level_spawnBloodStrip(copy, 1);
}

// Calls blood_spawnActorImpact on a 40-unit segment through other, at right angles to self's (or other's, or a random) heading.
void effect_hitReactActorImpact(Actor *self, Actor *other, u8 *result) {
    f32 angle;
    Vec3f from;
    Vec3f to;
    f32 dir[3]; // matching: an f32[3] (a Vec3f changes IDO's schedule); passed as a Vec3f below
    f32 dx;
    f32 dz;

    if (self != NULL) {
        angle = self->theta - 90.0f;
    } else if (other != NULL) {
        angle = other->theta - 90.0f;
    } else {
        angle = math_randomFloat() * 360.0f;
    }
    math_dirFromAngleXZ(angle * 0.01745329238f, 1.0f, &dir[0], &dir[2]);
    dir[1] = 0.0f;
    dx = dir[0] * 20.0f;
    from.x = other->xpos + dx;
    from.y = other->ypos + 50.0f;
    dz = dir[2] * 20.0f;
    from.z = other->zpos + dz;
    to.x = other->xpos - dx;
    to.y = other->ypos + 50.0f;
    to.z = other->zpos - dz;
    blood_spawnActorImpact(other, &from, &to, (Vec3f *)dir, 0xFF, 1);
}

void effect_hitReactJointImpact(Actor *self, Actor *other, u8 *result) {
#if VERSION >= VERSION_US
    effect_spawnJointImpact(self, other);
    effect_startJointEmitterTask(self, other, 1000, 0xFF, 0);
#else
    effect_spawnJointImpact(self);
    effect_startJointEmitterTask(self, 1000, 0xFF, 0);
#endif
}

/* Hit reaction (gHitReactionProcs[34]): kills the victim `other` when it is a player with no energy left (the gore
 * and kill of effect_hitReactKill). In US, when the attacker `self` is MODEL_ROBO_SPIDER, it also sets the attacker's
 * energy to 0, and changes nothing else of the attacker. */
/* gHitReactionProcs[34]; 0x47 is MODEL_ROBO_SPIDER (census: tools/dyntrace/dyntrace.sh --focus 0x47,0x5A --frames 2060 L27). */
void effect_hitReactKillPlayerAndRoboSpider(Actor *self, Actor *other, u8 *result) {
    if (other->energy == 0 && other->playernumber != 0xFF) {
        blood_spawnHitEffects(other, 1, 1, 1, 1, 0, 0xFF, 1);
        func_15145A50(other);
        actor_kill(other, 6);
    }
#if VERSION >= VERSION_US
    if (self->character_type == MODEL_ROBO_SPIDER) {
        self->energy = 0;
    }
#endif
}

#if VERSION >= VERSION_US
void effect_hitReactRumble(Actor *self, Actor *other, u8 *result) {
    RumbleParams params;

    params.flags = 1;
    params.duration = (math_random() % 11U) + 20;
    params.strength = 8;
    params.updateKind = -1;
    params.playerMask = 1;
    cont_spawnRumble(&params, 0, 0xFF, 0);
}
#endif
