// Test when StartPicture (rt64_conker_start.h) copies a color slot, with stand-ins for the RT64 types.
#include "../rt64_conker_start.h"

using namespace RT64;

static constexpr uint32_t Slot1 = 0x100000, Slot2 = 0x200000, ShadowMap = 0x400000;
static constexpr int Black = 0;
static RenderWorker worker;
static Conker::StartPicture start;

static void original(RenderTarget &target, uint32_t slot, int drawn, bool paced = true) {
    start.begin(false, paced);
    start.copy(&worker, target, slot);
    target.texture->content = drawn;
}

// The pixels that a sample starts from.
static int sample(RenderTarget &target, uint32_t slot) {
    target.texture->content = Black;
    start.begin(true, true);
    start.copy(&worker, target, slot);
    return target.texture->content;
}

int main() {
    RenderTarget a(1), b(2), scratch(Black);

    // With interpolation off there is no copy and no texture.
    const int targets = liveTextures;
    for (int i = 0; i < 100; i++) original(a, Slot1, 1, false);
    CHECK(sample(scratch, Slot1) == Black && worker.commandList->copies == 0 && liveTextures == targets);

    // Each sample of a picture starts from the pixels before its original, and never from an older copy.
    original(a, Slot1, 101);
    for (int i = 0; i < 3; i++) CHECK(sample(scratch, Slot1) == 1);
    CHECK(scratch.resolve);
    original(b, Slot2, 102);
    CHECK(sample(scratch, Slot2) == 2 && sample(scratch, Slot1) == Black);

    // A cut or a hold has no sample. The next original replaces the copy.
    original(a, Slot1, 103);
    original(b, Slot2, 104);
    CHECK(sample(scratch, Slot2) == 102 && sample(scratch, Slot1) == Black);

    // A task without a color slot forgets the copy of the task before.
    start.begin(false, true);
    CHECK(sample(scratch, Slot2) == Black && sample(scratch, Slot1) == Black);

    // Other targets before the slot do not count.
    start.begin(false, true);
    start.copy(&worker, a, ShadowMap);
    start.copy(&worker, a, Slot1);
    CHECK(sample(scratch, Slot1) == 103);

    // A second draw into the slot does not copy again, in the original or in the sample.
    a.texture->content = 50;
    start.begin(false, true);
    start.copy(&worker, a, Slot1);
    a.texture->content = 51;
    start.copy(&worker, a, Slot1);
    CHECK(sample(scratch, Slot1) == 50);
    scratch.texture->content = 60;
    start.copy(&worker, scratch, Slot1);
    CHECK(scratch.texture->content == 60);

    // In a task that draws to both slots, only the first one gets a copy.
    RenderTarget second(Black);
    a.texture->content = 70;
    b.texture->content = 80;
    start.begin(false, true);
    start.copy(&worker, a, Slot1);
    start.copy(&worker, b, Slot2);
    start.begin(true, true);
    scratch.texture->content = Black;
    start.copy(&worker, scratch, Slot1);
    start.copy(&worker, second, Slot2);
    CHECK(scratch.texture->content == 70 && second.texture->content == Black);
    CHECK(sample(second, Slot2) == Black);

    // A sample with another size, format or sample count stays black.
    RenderTarget wide(Black, 16, 6), tall(Black, 8, 12), format(Black, 8, 6, RenderFormat::B), msaa(Black, 8, 6, RenderFormat::A, 4);
    original(a, Slot1, 1);
    for (RenderTarget *other : {&wide, &tall, &format, &msaa}) CHECK(sample(*other, Slot1) == Black);

    // All originals so far have one size and format, so they share one texture.
    CHECK(worker.ownDevice.created == 1);

    // Each change of the original replaces the one copy texture.
    const int live = liveTextures;
    peakTextures = live;
    for (int i = 0; i < 1000; i++) {
        RenderTarget resized(i, 10 + i % 3);
        original(resized, i % 2 ? Slot1 : Slot2, i);
        RenderTarget same(Black, 10 + i % 3);
        CHECK(sample(same, i % 2 ? Slot1 : Slot2) == i);
    }
    CHECK(liveTextures == live && peakTextures <= live + 2 && worker.ownDevice.created == 1001);
    puts("StartPicture cases passed");
}
