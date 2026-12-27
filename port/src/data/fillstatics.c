/*
 * The start-up fills of the static initializers that hold an address in a 32-bit word. In a
 * 64-bit build such an initializer is not a link-time constant, so a port edit in each of these game
 * files defines the object without the address and a function that writes it. main calls port_fillStatics
 * before boot_entry, so the addresses are in place before any game code runs. The 32-bit build runs the same
 * fills.
 */
#include "port/fillstatics.h"

void port_fillBoltChain(void);
void port_fillBootMain(void);
void port_fillCharacterWatcher(void);
void port_fillDynModel(void);
void port_fillEffectActor(void);
void port_fillEffectObj(void);
void port_fillFadeBurst(void);
void port_fillFloorSprite(void);
void port_fillFontLoad(void);
void port_fillHoltenRope(void);
void port_fillLevelSprites(void);
void port_fillLightning(void);
void port_fillModelEffect(void);
void port_fillObjectList(void);
void port_fillObjectUpdate(void);
void port_fillPlayerMarker(void);
void port_fillQuadParticle(void);
void port_fillRingEffect(void);
void port_fillScreenSprite(void);
void port_fillSpinDebris(void);
void port_fillSpriteParticle(void);
void port_fillStreakParticle(void);
void port_fillStrip(void);
void port_fillStyleParticle(void);
void port_fillTextureTables(void);
void port_fillTimedEffect(void);

void port_fillStatics(void) {
    port_fillBoltChain();
    port_fillBootMain();
    port_fillCharacterWatcher();
    port_fillDynModel();
    port_fillEffectActor();
    port_fillEffectObj();
    port_fillFadeBurst();
    port_fillFloorSprite();
    port_fillFontLoad();
    port_fillHoltenRope();
    port_fillLevelSprites();
    port_fillLightning();
    port_fillModelEffect();
    port_fillObjectList();
    port_fillObjectUpdate();
    port_fillPlayerMarker();
    port_fillQuadParticle();
    port_fillRingEffect();
    port_fillScreenSprite();
    port_fillSpinDebris();
    port_fillSpriteParticle();
    port_fillStreakParticle();
    port_fillStrip();
    port_fillStyleParticle();
    port_fillTextureTables();
    port_fillTimedEffect();
}
